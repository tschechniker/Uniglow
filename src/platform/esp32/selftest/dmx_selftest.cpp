// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef UNIGLOW_DMX_SELFTEST

#include "platform/esp32/selftest/dmx_selftest.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cinttypes>

#include "driver/gpio.h"
#include "driver/mcpwm_cap.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_rom_gpio.h"
#include "hal/mcpwm_ll.h"
#include "hal/uart_ll.h"
#include "hal/uart_periph.h"
#include "platform/esp32/board_pins.h"
#include "uniglow/dmx_timing.h"

namespace uniglow::selftest {

namespace {

constexpr char kTag[] = "selftest";
constexpr uart_port_t kPort = UART_NUM_2;
constexpr int kPriority = 3;  // the same for all interrupts, so they do not nest
constexpr uint32_t kReadBytes = 64;
constexpr uint32_t kSilenceBits = 22;  // after the last slot
constexpr uint32_t kReportMs = 10000;
constexpr uint32_t kReceiverInterrupts =
    UART_INTR_RXFIFO_FULL | UART_INTR_RXFIFO_TOUT | UART_INTR_BRK_DET | UART_INTR_RXFIFO_OVF;

const EspDmxOutput* output = nullptr;
TaskHandle_t checker = nullptr;

// Checksums of the latest frames that may arrive.
std::array<std::atomic<uint32_t>, 8> expected{};
uint32_t expectedCount = 0;

// --- Received frames ---

struct Received {
  // Longer than a frame, so that additional slots are noticed. The UART
  // receives the break as one more slot with the value 0.
  std::array<uint8_t, DmxFrame::size() + 64> slots;
  size_t size = 0;
  bool overflow = false;
  std::atomic<bool> isFull{false};
};
Received received[2];
size_t receiving = 0;
bool isMeasured = false;  // the gap after this frame, the UART can report it twice
bool isSynchronized = false;
std::atomic<uint32_t> unchecked{0};

// --- Measured edges ---

mcpwm_cap_channel_handle_t channels[2];  // falling, rising
constexpr uint32_t kFalling = MCPWM_LL_EVENT_CAPTURE(0);
constexpr uint32_t kRising = MCPWM_LL_EVENT_CAPTURE(1);
uint32_t ticksPerUs = 80;

enum class Edge : uint8_t { None, BreakStart, BreakEnd, DataStart };
Edge awaited = Edge::None;
uint32_t breakStart = 0;
uint32_t breakEnd = 0;
uint32_t previousStart = 0;
bool hasPrevious = false;

std::atomic<uint32_t> measured{0};
std::atomic<uint32_t> unmeasured{0};
std::atomic<uint32_t> shortestBreak{UINT32_MAX};  // in ticks, like the following
std::atomic<uint32_t> longestBreak{0};
std::atomic<uint32_t> shortestMark{UINT32_MAX};
std::atomic<uint32_t> longestMark{0};
std::atomic<uint32_t> shortestPeriod{UINT32_MAX};
std::atomic<uint32_t> longestPeriod{0};

inline uart_dev_t* uart() { return UART_LL_GET_HW(2); }

void IRAM_ATTR keepLower(std::atomic<uint32_t>& lowest, uint32_t value) {
  if (value < lowest.load(std::memory_order_relaxed)) lowest.store(value, std::memory_order_relaxed);
}

void IRAM_ATTR keepHigher(std::atomic<uint32_t>& highest, uint32_t value) {
  if (value > highest.load(std::memory_order_relaxed)) {
    highest.store(value, std::memory_order_relaxed);
  }
}

void IRAM_ATTR increase(std::atomic<uint32_t>& counter) {
  counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}

void IRAM_ATTR stopMeasuring(bool complete) {
  mcpwm_ll_intr_enable(MCPWM_LL_GET_HW(0), kFalling | kRising, false);
  awaited = Edge::None;
  if (complete) {
    increase(measured);
  } else {
    increase(unmeasured);
    hasPrevious = false;
  }
}

// Between two frames. The data itself has too many edges to look at them all.
void IRAM_ATTR startMeasuring() {
  if (awaited != Edge::None) stopMeasuring(false);
  awaited = Edge::BreakStart;
  mcpwm_ll_intr_clear_status(MCPWM_LL_GET_HW(0), kFalling | kRising);
  mcpwm_ll_intr_enable(MCPWM_LL_GET_HW(0), kFalling | kRising, true);
}

bool IRAM_ATTR onEdge(mcpwm_cap_channel_handle_t, const mcpwm_capture_event_data_t* event, void*) {
  const uint32_t time = event->cap_value;
  const bool isFalling = event->cap_edge == MCPWM_CAP_EDGE_NEG;
  if (awaited == Edge::None) return false;
  if (isFalling != (awaited != Edge::BreakEnd)) {
    stopMeasuring(false);  // an edge was missed
    return false;
  }
  switch (awaited) {
    case Edge::BreakStart:
      breakStart = time;
      awaited = Edge::BreakEnd;
      break;
    case Edge::BreakEnd:
      breakEnd = time;
      awaited = Edge::DataStart;
      break;
    default:
      keepLower(shortestBreak, breakEnd - breakStart);
      keepHigher(longestBreak, breakEnd - breakStart);
      keepLower(shortestMark, time - breakEnd);
      keepHigher(longestMark, time - breakEnd);
      if (hasPrevious) {
        keepLower(shortestPeriod, breakStart - previousStart);
        keepHigher(longestPeriod, breakStart - previousStart);
      }
      previousStart = breakStart;
      hasPrevious = true;
      stopMeasuring(true);
      break;
  }
  return false;
}

void IRAM_ATTR readFifo(Received& frame) {
  while (uart_ll_get_rxfifo_len(uart()) > 0) {
    uint8_t slot = 0;
    uart_ll_read_rxfifo(uart(), &slot, 1);
    if (frame.size < frame.slots.size()) frame.slots[frame.size++] = slot;
  }
}

void IRAM_ATTR onReceive(void*) {
  const uint32_t status = uart_ll_get_intsts_mask(uart());
  uart_ll_clr_intsts_mask(uart(), status);
  Received& frame = received[receiving];
  readFifo(frame);
  if (status & UART_INTR_RXFIFO_OVF) frame.overflow = true;
  if (!(status & UART_INTR_BRK_DET)) {
    const bool isComplete = frame.size == DmxFrame::size();
    if (isSynchronized && isComplete && !isMeasured && (status & UART_INTR_RXFIFO_TOUT)) {
      isMeasured = true;
      startMeasuring();
    }
    return;
  }
  // A break ends the frame.
  if (isSynchronized && !isMeasured) {
    increase(unmeasured);
    hasPrevious = false;
  }
  isMeasured = false;
  Received& other = received[1 - receiving];
  if (!isSynchronized || other.isFull.load(std::memory_order_acquire)) {
    if (isSynchronized) increase(unchecked);
    isSynchronized = true;
    frame.size = 0;
    frame.overflow = false;
    return;
  }
  frame.isFull.store(true, std::memory_order_release);
  receiving = 1 - receiving;
  BaseType_t mustYield = pdFALSE;
  vTaskNotifyGiveFromISR(checker, &mustYield);
  if (mustYield == pdTRUE) portYIELD_FROM_ISR();
}

// --- Result ---

struct Result {
  uint32_t good = 0;
  uint32_t wrongLength = 0;
  uint32_t wrongStartCode = 0;
  uint32_t wrongContent = 0;
  uint32_t overflows = 0;
  size_t lastWrongLength = 0;
};

void check(const Received& frame, Result& result) {
  // The last slot is the break itself.
  constexpr size_t kSize = DmxFrame::size() + 1;
  if (frame.overflow) {
    ++result.overflows;
  } else if (frame.size != kSize || frame.slots[kSize - 1] != 0) {
    ++result.wrongLength;
    result.lastWrongLength = frame.size;
  } else if (frame.slots[0] != DmxFrame::kStartCode) {
    ++result.wrongStartCode;
  } else {
    const uint32_t checksum = esp_rom_crc32_le(0, frame.slots.data() + 1, Universe::size());
    const bool isKnown =
        std::any_of(expected.begin(), expected.end(),
                    [checksum](const auto& entry) { return entry.load() == checksum; });
    ++(isKnown ? result.good : result.wrongContent);
  }
}

double microseconds(uint32_t ticks) { return static_cast<double>(ticks) / ticksPerUs; }

void report(const Result& result) {
  const uint32_t bad =
      result.wrongLength + result.wrongStartCode + result.wrongContent + result.overflows;
  // One tick of tolerance: both ends of the interval are rounded.
  const auto lasts = [](uint32_t ticks, uint32_t us) { return ticks + 1 >= us * ticksPerUs; };
  const bool passed = result.good > 0 && bad == 0 && measured > 0 &&
                      lasts(shortestBreak, DmxTiming::kBreakUs) &&
                      lasts(shortestMark, DmxTiming::kMarkUs);
  ESP_LOGI(kTag, "%s: %" PRIu32 " good, %" PRIu32 " bad (length %" PRIu32 ", start code %" PRIu32
           ", content %" PRIu32 ", overflow %" PRIu32 "; last wrong length %u), %" PRIu32 " unchecked",
           passed ? "PASS" : "FAIL", result.good, bad, result.wrongLength, result.wrongStartCode,
           result.wrongContent, result.overflows, static_cast<unsigned>(result.lastWrongLength),
           unchecked.load());
  ESP_LOGI(kTag, "sent %" PRIu32 ", repeated %" PRIu32 ", late %" PRIu32 "; measured %" PRIu32
           ", not measured %" PRIu32, output->sentFrames(), output->repeatedFrames(),
           output->lateFrames(), measured.load(), unmeasured.load());
  if (measured == 0) return;
  ESP_LOGI(kTag, "us: break %.2f to %.2f, mark %.2f to %.2f, period %.2f to %.2f",
           microseconds(shortestBreak), microseconds(longestBreak), microseconds(shortestMark),
           microseconds(longestMark), microseconds(shortestPeriod), microseconds(longestPeriod));
}

void checkerTask(void*) {
  static Result result;
  size_t next = 0;
  TickType_t reportAt = xTaskGetTickCount() + pdMS_TO_TICKS(kReportMs);
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
    while (received[next].isFull.load(std::memory_order_acquire)) {
      Received& frame = received[next];
      check(frame, result);
      frame.size = 0;
      frame.overflow = false;
      frame.isFull.store(false, std::memory_order_release);
      next = 1 - next;
    }
    if (static_cast<int32_t>(xTaskGetTickCount() - reportAt) >= 0) {
      reportAt += pdMS_TO_TICKS(kReportMs);
      report(result);
    }
  }
}

bool startCapture() {
  mcpwm_cap_timer_handle_t timer = nullptr;
  mcpwm_capture_timer_config_t timerConfig{};
  timerConfig.clk_src = MCPWM_CAPTURE_CLK_SRC_DEFAULT;
  if (mcpwm_new_capture_timer(&timerConfig, &timer) != ESP_OK) return false;
  uint32_t resolution = 0;
  if (mcpwm_capture_timer_get_resolution(timer, &resolution) != ESP_OK) return false;
  ticksPerUs = resolution / 1000000;
  mcpwm_capture_event_callbacks_t callbacks{};
  callbacks.on_cap = onEdge;
  for (size_t i = 0; i < 2; ++i) {
    mcpwm_capture_channel_config_t config{};
    config.gpio_num = pins::kDmxTx;
    config.intr_priority = kPriority;
    config.prescale = 1;
    config.flags.neg_edge = i == 0;
    config.flags.pos_edge = i == 1;
    if (mcpwm_new_capture_channel(timer, &config, &channels[i]) != ESP_OK ||
        mcpwm_capture_channel_register_event_callbacks(channels[i], &callbacks, nullptr) != ESP_OK ||
        mcpwm_capture_channel_enable(channels[i]) != ESP_OK) {
      return false;
    }
  }
  mcpwm_ll_intr_enable(MCPWM_LL_GET_HW(0), kFalling | kRising, false);
  return mcpwm_capture_timer_enable(timer) == ESP_OK &&
         mcpwm_capture_timer_start(timer) == ESP_OK;
}

bool startReceiver() {
  uart_config_t config{};
  config.baud_rate = static_cast<int>(DmxTiming::kBitsPerSecond);
  config.data_bits = UART_DATA_8_BITS;
  config.parity = UART_PARITY_DISABLE;
  config.stop_bits = UART_STOP_BITS_2;
  config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  config.source_clk = UART_SCLK_XTAL;
  if (uart_param_config(kPort, &config) != ESP_OK) return false;
  uart_ll_disable_intr_mask(uart(), UART_LL_INTR_MASK);
  // The pin is an output of UART1 and, at the same time, an input here.
  gpio_input_enable(pins::kDmxTx);
  esp_rom_gpio_connect_in_signal(
      pins::kDmxTx, UART_PERIPH_SIGNAL(kPort, SOC_UART_PERIPH_SIGNAL_RX), false);
  uart_ll_set_rxfifo_full_thr(uart(), kReadBytes);
  uart_ll_set_rx_tout(uart(), kSilenceBits);
  uart_ll_rxfifo_rst(uart());
  if (esp_intr_alloc(uart_periph_signal[kPort].irq, ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM,
                     onReceive, nullptr, nullptr) != ESP_OK) {
    return false;
  }
  uart_ll_clr_intsts_mask(uart(), UART_LL_INTR_MASK);
  uart_ll_ena_intr_mask(uart(), kReceiverInterrupts);
  return true;
}

}  // namespace

bool start(const EspDmxOutput& tested) {
  output = &tested;
  if (xTaskCreatePinnedToCore(checkerTask, "selftest", 4096, nullptr, 10, &checker,
                              xPortGetCoreID()) != pdPASS ||
      !startCapture() || !startReceiver()) {
    ESP_LOGE(kTag, "FAIL: the self-test cannot start");
    return false;
  }
  return true;
}

void expect(const Universe& universe) {
  expected[expectedCount++ % expected.size()] =
      esp_rom_crc32_le(0, universe.data(), Universe::size());
}

void sendTestImages(EspDmxOutput& tested, uint32_t count) {
  static Universe image;
  for (uint32_t i = 1; i <= count; ++i) {
    if (i % 40 != 0) {
      for (size_t k = 0; k < Universe::size(); ++k) {
        image.set(k, static_cast<uint8_t>(i * 31 + k * 7));
      }
      image.set(0, 0x55);
      image.set(Universe::size() - 1, static_cast<uint8_t>(i % 2 ? 0xFF : 0x00));
      expect(image);
      tested.send(image);
    }
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
  }
}

}  // namespace uniglow::selftest

#endif

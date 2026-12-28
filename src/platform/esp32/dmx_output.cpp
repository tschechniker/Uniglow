// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/esp32/dmx_output.h"

#include <algorithm>

#include "driver/gptimer.h"
#include "driver/uart.h"
#include "esp_attr.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "hal/uart_ll.h"
#include "hal/uart_periph.h"
#include "platform/esp32/board_pins.h"
#include "uniglow/dmx_timing.h"

namespace uniglow {

namespace {

constexpr char kTag[] = "dmx";
constexpr uart_port_t kPort = UART_NUM_1;
// Interrupts of the same priority do not interrupt each other.
constexpr int kPriority = 3;
// Refilled when half empty, which leaves 2.8 ms until a gap would arise. DMX
// allows gaps between slots.
constexpr uint32_t kRefillBytes = 64;
// The timer counts whole microseconds, so an interval can be one shorter.
constexpr uint32_t kRoundingUs = 1;
constexpr uint32_t kSoonUs = 10;

inline uart_dev_t* uart() { return UART_LL_GET_HW(1); }

bool succeeded(const char* step, esp_err_t error) {
  if (error == ESP_OK) return true;
  ESP_LOGE(kTag, "%s failed: %s", step, esp_err_to_name(error));
  return false;
}

}  // namespace

// Does not reserve the pin, because the UART takes it over later.
void EspDmxOutput::holdLine() {
  esp_rom_gpio_pad_select_gpio(pins::kDmxTx);
  gpio_set_level(pins::kDmxTx, 1);  // before the pin becomes an output
  gpio_set_pull_mode(pins::kDmxTx, GPIO_PULLUP_ONLY);
  succeeded("pin", gpio_set_direction(pins::kDmxTx, GPIO_MODE_OUTPUT));
}

bool EspDmxOutput::configure() {
  uart_config_t config{};
  config.baud_rate = static_cast<int>(DmxTiming::kBitsPerSecond);
  config.data_bits = UART_DATA_8_BITS;
  config.parity = UART_PARITY_DISABLE;
  config.stop_bits = UART_STOP_BITS_2;
  config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  config.source_clk = UART_SCLK_XTAL;  // 40 MHz / 160 is exact
  if (!succeeded("UART", uart_param_config(kPort, &config))) return false;

  uart_ll_disable_intr_mask(uart(), UART_LL_INTR_MASK);
  uart_ll_clr_intsts_mask(uart(), UART_LL_INTR_MASK);
  uart_ll_set_txfifo_empty_thr(uart(), kRefillBytes);
  uart_ll_set_tx_idle_num(uart(), 0);
  if (!succeeded("UART pin", uart_set_pin(kPort, pins::kDmxTx, UART_PIN_NO_CHANGE,
                                          UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE)) ||
      !succeeded("UART interrupt",
                 esp_intr_alloc(uart_periph_signal[kPort].irq,
                                ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM, onUart, this, nullptr))) {
    return false;
  }

  gptimer_config_t timerConfig{};
  timerConfig.clk_src = GPTIMER_CLK_SRC_DEFAULT;
  timerConfig.direction = GPTIMER_COUNT_UP;
  timerConfig.resolution_hz = 1000000;
  timerConfig.intr_priority = kPriority;
  gptimer_alarm_config_t alarm{};
  alarm.alarm_count = nextPeriodUs_;
  gptimer_event_callbacks_t callbacks{};
  callbacks.on_alarm = onAlarm;
  return succeeded("timer", gptimer_new_timer(&timerConfig, &timer_)) &&
         succeeded("alarm", gptimer_set_alarm_action(timer_, &alarm)) &&
         succeeded("callback", gptimer_register_event_callbacks(timer_, &callbacks, this)) &&
         succeeded("enable", gptimer_enable(timer_)) && succeeded("start", gptimer_start(timer_));
}

bool EspDmxOutput::start(TaskHandle_t frameTask) {
  frameTask_ = frameTask;
  started_ = configure();
  return started_;
}

bool EspDmxOutput::send(const Universe& universe) {
  buffer_.publish(universe);
  watchdog_.update(sentFrames(), static_cast<uint32_t>(esp_timer_get_time() / 1000));
  return started_;
}

// --- Interrupts ---

uint64_t IRAM_ATTR EspDmxOutput::now() const {
  unsigned long long timeUs = 0;
  gptimer_get_raw_count(timer_, &timeUs);
  return timeUs;
}

void IRAM_ATTR EspDmxOutput::setAlarm(uint64_t timeUs) {
  gptimer_alarm_config_t alarm;  // on the stack, because constants are not in the internal memory
  alarm.alarm_count = timeUs;
  alarm.reload_count = 0;
  alarm.flags.auto_reload_on_alarm = false;
  gptimer_set_alarm_action(timer_, &alarm);
}

// Each interval starts at the edge before it. A late interrupt can therefore
// make it longer, but never shorter.
bool IRAM_ATTR EspDmxOutput::onAlarm(gptimer_handle_t, const gptimer_alarm_event_data_t*,
                                     void* output) {
  auto& self = *static_cast<EspDmxOutput*>(output);
  if (self.step_ == Step::Break) {
    uart_ll_inverse_signal(uart(), 0);
    self.step_ = Step::Mark;
    self.setAlarm(self.now() + DmxTiming::kMarkUs + kRoundingUs);
    return false;
  }
  if (self.step_ == Step::Mark) {
    self.step_ = Step::Data;
    self.fillFifo();
    self.setAlarm(std::max(self.nextPeriodUs_, self.now() + kSoonUs));
    return false;
  }
  return self.beginPeriod();
}

bool IRAM_ATTR EspDmxOutput::beginPeriod() {
  nextPeriodUs_ += DmxTiming::kPeriodUs;
  setAlarm(std::max(nextPeriodUs_, now() + kSoonUs));
  if (step_ == Step::Data) {
    // Never cut a frame off.
    isWaiting_ = true;
    late_.store(late_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
  } else {
    beginFrame();
  }
  BaseType_t mustYield = pdFALSE;
  vTaskNotifyGiveFromISR(frameTask_, &mustYield);
  return mustYield == pdTRUE;
}

void IRAM_ATTR EspDmxOutput::beginFrame() {
  next_ = buffer_.nextFrame();
  if (!next_) return;
  remaining_ = DmxFrame::size();
  step_ = Step::Break;
  // The UART cannot send a break before the data, so invert the idle line.
  uart_ll_inverse_signal(uart(), UART_SIGNAL_TXD_INV);
  setAlarm(now() + DmxTiming::kBreakUs + kRoundingUs);
}

void IRAM_ATTR EspDmxOutput::fillFifo() {
  const size_t count = std::min<size_t>(remaining_, uart_ll_get_txfifo_len(uart()));
  uart_ll_write_txfifo(uart(), next_, count);
  next_ += count;
  remaining_ -= count;
  if (remaining_ > 0) {
    uart_ll_clr_intsts_mask(uart(), UART_INTR_TXFIFO_EMPTY);
    uart_ll_ena_intr_mask(uart(), UART_INTR_TXFIFO_EMPTY);
  } else {
    // The last slots are still in the FIFO.
    uart_ll_disable_intr_mask(uart(), UART_INTR_TXFIFO_EMPTY);
    uart_ll_clr_intsts_mask(uart(), UART_INTR_TX_DONE);
    uart_ll_ena_intr_mask(uart(), UART_INTR_TX_DONE);
  }
}

void IRAM_ATTR EspDmxOutput::onUart(void* output) {
  auto& self = *static_cast<EspDmxOutput*>(output);
  const uint32_t status = uart_ll_get_intsts_mask(uart());
  uart_ll_clr_intsts_mask(uart(), status);
  if (status & UART_INTR_TXFIFO_EMPTY) {
    self.fillFifo();
  } else if (status & UART_INTR_TX_DONE) {
    uart_ll_disable_intr_mask(uart(), UART_INTR_TX_DONE);
    self.step_ = Step::Idle;
    self.sent_.store(self.sent_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    if (self.isWaiting_) {
      self.isWaiting_ = false;
      self.beginFrame();
    }
  }
}

}  // namespace uniglow

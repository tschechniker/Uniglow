// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>

#include "driver/gptimer_types.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "uniglow/dmx.h"
#include "uniglow/dmx_frame.h"
#include "uniglow/dmx_watchdog.h"

namespace uniglow {

// Sends DMX512 with UART1 to an RS485 driver. A timer starts a frame every
// 25 ms and times the break and the mark after it, and interrupts feed the UART.
// They repeat the last frame if there is no new one, so the signal does not
// depend on any task.
//
// Interrupts use the object, so it must be in the internal memory.
class EspDmxOutput : public DmxOutput {
 public:
  // Keeps the line idle until start(). Call as early as possible.
  static void holdLine();

  // The interrupts run on the core of the caller. The task is notified at the
  // start of every period, when it is time to compute the next frame. Must only
  // be called once. The signal begins with the first frame.
  bool start(TaskHandle_t frameTask);

  bool send(const Universe& universe) override;
  // Up to date as long as frames are given to send().
  DmxState state() const override { return started_ ? watchdog_.state() : DmxState::Failed; }

  uint32_t sentFrames() const { return sent_.load(std::memory_order_relaxed); }
  uint32_t repeatedFrames() const { return buffer_.repeated(); }
  // Frames that started late because the previous one was not finished.
  uint32_t lateFrames() const { return late_.load(std::memory_order_relaxed); }

 private:
  enum class Step : uint8_t { Idle, Break, Mark, Data };

  static bool onAlarm(gptimer_handle_t timer, const gptimer_alarm_event_data_t* event,
                      void* output);
  static void onUart(void* output);
  bool beginPeriod();
  void beginFrame();
  void fillFifo();
  uint64_t now() const;
  void setAlarm(uint64_t timeUs);
  bool configure();

  DmxFrameBuffer buffer_;
  std::atomic<uint32_t> sent_{0};
  std::atomic<uint32_t> late_{0};
  TaskHandle_t frameTask_ = nullptr;
  gptimer_handle_t timer_ = nullptr;
  bool started_ = false;
  DmxWatchdog watchdog_;

  // Interrupts only.
  Step step_ = Step::Idle;
  const uint8_t* next_ = nullptr;  // the next slot to send
  size_t remaining_ = 0;
  uint64_t nextPeriodUs_ = DmxTiming::kPeriodUs;
  bool isWaiting_ = false;  // the next frame is due
};

}  // namespace uniglow

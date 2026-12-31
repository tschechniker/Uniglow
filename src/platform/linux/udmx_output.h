// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "platform/linux/kernel.h"
#include "platform/linux/paced_dmx_output.h"
#include "platform/linux/udmx_device.h"
#include "uniglow/dmx.h"

namespace uniglow {

// Sends to a uDMX adapter in its own thread, because the adapter is slow: all
// channels take at least 40 ms, and several times as long if the transfer has to be
// repeated. So it only sends the channels that fixtures use, and all of them when
// that changes. It asks for a frame right before it sends one, and repeats the
// last one if there is no new one in time. Finds the adapter again after it was unplugged.
class UdmxOutput : public PacedDmxOutput {
 public:
  struct Timing {
    std::chrono::milliseconds period{25};    // between the starts of two frames, at least
    std::chrono::milliseconds answer{10};    // to wait for a frame, at most
    std::chrono::milliseconds busy{50};      // until a frame is computed without a request
    std::chrono::milliseconds retry{100};    // after an error
    std::chrono::milliseconds search{1000};  // for an adapter
  };

  // Without an adapter, the output is simulated until one is connected for the
  // first time. If it is required, that is a fault.
  UdmxOutput(Kernel& kernel, udmx::UsbPaths paths, bool isRequired, Timing timing);
  UdmxOutput(Kernel& kernel, udmx::UsbPaths paths, bool isRequired)
      : UdmxOutput(kernel, std::move(paths), isRequired, Timing()) {}
  // Sets all channels to 0. The adapter would repeat the last values forever.
  ~UdmxOutput() override;
  UdmxOutput(const UdmxOutput&) = delete;
  UdmxOutput& operator=(const UdmxOutput&) = delete;

  // Never waits for the adapter.
  bool send(const Universe& universe) override;
  DmxState state() const override { return state_; }
  bool waitForRequest(std::chrono::steady_clock::time_point until) override;

 private:
  void run();
  bool connect();
  void transmit();
  Universe requestFrame();
  void darken();
  void disconnect(udmx::Problem problem);
  void report(udmx::Problem problem);
  void sleep(std::chrono::milliseconds time);
  void sleepUntil(std::chrono::steady_clock::time_point time);

  const udmx::UsbPaths paths_;
  const Timing timing_;
  std::atomic<DmxState> state_;

  std::mutex mutex_;  // for the next four
  Universe latest_;
  bool isRequested_ = false;
  bool isAnswered_ = false;
  bool stop_ = false;
  std::condition_variable wake_;       // the thread, when it stops or gets a frame
  std::condition_variable requested_;  // who computes the frames

  // Only used by the thread.
  udmx::Adapter adapter_;
  int errors_ = 0;  // in a row
  size_t sentChannels_ = 0;  // of the last frame, 0 if the adapter needs all channels
  std::optional<udmx::Problem> reported_;
  std::chrono::steady_clock::time_point nextFrame_{};

  std::thread thread_;
};

}  // namespace uniglow

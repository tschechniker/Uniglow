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
#include "platform/linux/udmx_device.h"
#include "uniglow/dmx.h"

namespace uniglow {

// Sends to a uDMX adapter in its own thread, because the adapter is slow: all
// channels take at least 40 ms, and several times as long if the transfer has to be
// repeated. So it only sends the channels that fixtures use, and all of them when
// that changes. It always sends the latest frame, and repeats it if nothing
// changes. Finds the adapter again after it was unplugged.
class UdmxOutput : public DmxOutput {
 public:
  struct Timing {
    std::chrono::milliseconds period{33};    // between the starts of two frames, at least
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

 private:
  void run();
  bool connect();
  void transmit();
  void darken();
  void disconnect(udmx::Problem problem);
  void report(udmx::Problem problem);
  void sleep(std::chrono::milliseconds time);

  const udmx::UsbPaths paths_;
  const Timing timing_;
  std::atomic<DmxState> state_;

  std::mutex mutex_;  // for the next two
  Universe latest_;
  bool stop_ = false;
  std::condition_variable wake_;  // when it stops

  // Only used by the thread.
  udmx::Adapter adapter_;
  int errors_ = 0;  // in a row
  size_t sentChannels_ = 0;  // of the last frame, 0 if the adapter needs all channels
  std::optional<udmx::Problem> reported_;

  std::thread thread_;
};

}  // namespace uniglow

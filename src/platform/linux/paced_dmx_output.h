// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <thread>

#include "uniglow/dmx.h"

namespace uniglow {

// An output that may ask for frames, so that each one is computed right before
// it is sent. Otherwise the age of the frames would vary, and fades would stutter.
class PacedDmxOutput : public DmxOutput {
 public:
  // Returns true as soon as the output needs a frame. Returns false if it does not
  // ask for one until this time, or a little later if it is busy.
  virtual bool waitForRequest(std::chrono::steady_clock::time_point until) {
    std::this_thread::sleep_until(until);
    return false;
  }
};

}  // namespace uniglow

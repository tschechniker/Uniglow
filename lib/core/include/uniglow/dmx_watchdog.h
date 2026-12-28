// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/dmx.h"

namespace uniglow {

// Notices when an output no longer finishes frames, and when it works again.
class DmxWatchdog {
 public:
  static constexpr uint32_t kTimeoutMs = 100;  // four frames

  // Call regularly with the number of frames sent so far. Both numbers may
  // overflow.
  DmxState update(uint32_t sentFrames, uint32_t nowMs) {
    if (!isRunning_ || sentFrames != sentFrames_) {
      if (isRunning_) state_ = DmxState::Active;
      isRunning_ = true;
      sentFrames_ = sentFrames;
      changedAtMs_ = nowMs;
    } else if (nowMs - changedAtMs_ >= kTimeoutMs) {
      state_ = DmxState::Failed;
    }
    return state_;
  }

  DmxState state() const { return state_; }

 private:
  DmxState state_ = DmxState::Active;  // until the timeout proves the opposite
  bool isRunning_ = false;
  uint32_t sentFrames_ = 0;
  uint32_t changedAtMs_ = 0;
};

}  // namespace uniglow

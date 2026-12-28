// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "uniglow/dmx.h"
#include "uniglow/dmx_timing.h"

namespace uniglow {

// One frame as it is sent: the start code, then the channels 1 to 512.
class DmxFrame {
 public:
  static constexpr uint8_t kStartCode = 0;  // dimmer levels

  void set(const Universe& universe) {
    slots_[0] = kStartCode;
    std::copy_n(universe.data(), Universe::size(), slots_.begin() + 1);
  }

  const uint8_t* data() const { return slots_.data(); }
  static constexpr size_t size() { return DmxTiming::kSlots; }

 private:
  std::array<uint8_t, DmxTiming::kSlots> slots_{};
};

// Hands frames from the thread that computes them to the one that sends them,
// which can be an interrupt. Neither ever waits for the other. With three
// frames, one is being written, one is being sent and one is ready in between,
// so a frame never changes while it is sent.
class DmxFrameBuffer {
 public:
  // --- Computing thread ---

  // Replaces a frame that was not sent yet.
  void publish(const Universe& universe) {
    frames_[writing_].set(universe);
    writing_ = ready_.exchange(static_cast<uint8_t>(writing_ | kNew), std::memory_order_acq_rel) & kIndex;
  }

  // --- Sending thread ---

  // Returns the latest complete frame, or the previous one again if there is
  // none, or nothing before the first one. It stays unchanged until the next
  // call. Inline, so that it is part of the interrupt that calls it.
  [[gnu::always_inline]] const uint8_t* nextFrame() {
    if (ready_.load(std::memory_order_relaxed) & kNew) {
      sending_ = ready_.exchange(sending_, std::memory_order_acq_rel) & kIndex;
      hasFrame_ = true;
    } else if (hasFrame_) {
      repeated_.store(repeated_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    } else {
      return nullptr;
    }
    return frames_[sending_].data();
  }

  // --- Any thread ---

  // How many times a frame was sent again because the next one was late.
  uint32_t repeated() const { return repeated_.load(std::memory_order_relaxed); }

 private:
  static constexpr uint8_t kIndex = 3;
  static constexpr uint8_t kNew = 4;

  std::array<DmxFrame, 3> frames_;
  uint8_t writing_ = 0;
  std::atomic<uint8_t> ready_{1};
  uint8_t sending_ = 2;
  bool hasFrame_ = false;
  std::atomic<uint32_t> repeated_{0};
};

}  // namespace uniglow

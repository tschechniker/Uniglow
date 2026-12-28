// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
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

}  // namespace uniglow

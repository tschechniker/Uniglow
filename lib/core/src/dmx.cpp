// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/dmx.h"

#include <algorithm>

namespace uniglow {

bool Universe::set(size_t index, uint8_t value) {
  if (index >= kUniverseSize) return false;
  channels_[index] = value;
  usedSize_ = std::max(usedSize_, index + 1);
  return true;
}

uint8_t Universe::get(size_t index) const { return index < kUniverseSize ? channels_[index] : 0; }

}  // namespace uniglow

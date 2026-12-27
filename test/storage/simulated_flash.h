// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

// The flash below the original NVS code. Like the real one, writing can only
// clear bits, and erasing sets all bits of a sector.
struct SimulatedFlash {
  std::vector<uint8_t> data;
  long steps = 0;   // writes and erased sectors so far
  long erases = 0;
  long cutAt = -1;  // the power fails during this step
  bool tear = false;  // half of that step still happens
  bool hasPower = true;
  bool canRead = true;

  void clear(size_t size) {
    *this = {};
    data.assign(size, 0xFF);
  }
  void cutPowerAfter(long count, bool tearStep) {
    cutAt = steps + count;
    tear = tearStep;
  }
  void restorePower() {
    hasPower = true;
    cutAt = -1;
  }
  bool step() {
    if (steps++ == cutAt) hasPower = false;
    return hasPower;
  }
};

extern SimulatedFlash flash;

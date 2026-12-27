// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>

#include "uniglow/engine.h"

namespace uniglow {

class SteadyClock : public Clock {
 public:
  uint32_t nowMs() const override {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
  }
};

}  // namespace uniglow

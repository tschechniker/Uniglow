// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esp_timer.h"
#include "uniglow/engine.h"

namespace uniglow {

class EspClock : public Clock {
 public:
  uint32_t nowMs() const override { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }
};

}  // namespace uniglow

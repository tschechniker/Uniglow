// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/name.h"

namespace uniglow {

constexpr size_t kMaxSwitches = 5;
constexpr size_t kMaxSwitchChannels = 32;  // per switch

enum class SwitchMode : uint8_t {
  Toggle,     // stays on until it is switched off
  Momentary,  // only on while somebody holds it
};

// A channel that gets a raw DMX value while the switch is on, instead of the
// one from its function.
struct SwitchChannel {
  uint32_t fixtureId = 0;  // of the whole fixture, not of a section
  uint16_t offset = 0;     // counts from 0, relative to the start address
  uint8_t value = 0;
};

// Something that a user operates by hand, for example a fog machine or the
// strobe program of a light. Neither scenes nor the music change it. Uniglow
// does not know what the device does with the value, so the flash limit does
// not cover it.
struct ShowSwitch {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;
  Name name;
  SwitchMode mode = SwitchMode::Toggle;
  uint8_t channelCount = 0;
  std::array<SwitchChannel, kMaxSwitchChannels> channels{};

  // Returns false if there is no room or if it already has the channel.
  bool add(const SwitchChannel& channel);
  bool uses(uint32_t fixtureId) const;
  void removeFixture(uint32_t fixtureId);
};

// The ids of the switches that are on, in the order in which they were
// switched on.
class SwitchSet {
 public:
  bool has(uint32_t id) const;
  void set(uint32_t id, bool on);  // does nothing if there is no room
  const std::array<uint32_t, kMaxSwitches>& ids() const { return ids_; }

 private:
  std::array<uint32_t, kMaxSwitches> ids_{};  // 0: free, only at the end
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/dmx.h"

namespace uniglow {

constexpr size_t kMaxFixtures = 64;
constexpr size_t kMaxFixtureChannels = 32;

// What a fixture can do. Effects and scenes only know capabilities, never
// channel numbers.
enum class Capability : uint8_t {
  Dimmer,
  Red,
  Green,
  Blue,
  White,
  Amber,
  Uv,
  Pan,
  Tilt,
  ColorWheel,
  Gobo,
  Shutter,
};
constexpr size_t kCapabilityCount = 12;

// Discrete capabilities have fixed steps. They switch instead of fading.
constexpr bool isDiscrete(Capability capability) { return capability >= Capability::ColorWheel; }

// Light sources that a missing dimmer channel is emulated on.
constexpr bool isEmitter(Capability capability) {
  return capability >= Capability::Red && capability <= Capability::Uv;
}

constexpr uint16_t kFullValue = 65535;
constexpr uint16_t kCenterValue = 32768;

// The state of one fixture, independent of its channel layout.
//  - Continuous capabilities use the full 16-bit range.
//  - ColorWheel and Gobo hold the raw DMX value (0..255) of the slot.
//  - Shutter is 0 (closed) or 1 (open).
// The default is dark, centered and with an open shutter.
class FixtureState {
 public:
  constexpr FixtureState() {
    values_[static_cast<size_t>(Capability::Pan)] = kCenterValue;
    values_[static_cast<size_t>(Capability::Tilt)] = kCenterValue;
    values_[static_cast<size_t>(Capability::Shutter)] = 1;
  }

  constexpr uint16_t get(Capability capability) const {
    return values_[static_cast<size_t>(capability)];
  }
  constexpr FixtureState& set(Capability capability, uint16_t value) {
    values_[static_cast<size_t>(capability)] = value;
    return *this;
  }

 private:
  std::array<uint16_t, kCapabilityCount> values_{};
};

// Maps one capability to a channel, or to two for 16-bit resolution. Offsets
// count from 0, relative to the start address of the fixture.
struct ChannelMapping {
  static constexpr int16_t kNoFine = -1;

  Capability capability = Capability::Dimmer;
  uint16_t offset = 0;
  int16_t fineOffset = kNoFine;
};

// The channel layout of a fixture type.
struct FixtureProfile {
  uint16_t footprint = 0;  // number of channels, including unused ones
  uint8_t mappingCount = 0;
  std::array<ChannelMapping, kMaxFixtureChannels> mappings{};
  // Raw DMX values, because manufacturers use different ranges. Strobe ranges
  // are deliberately not supported: they would bypass the flash limit.
  uint8_t shutterOpen = 255;
  uint8_t shutterClosed = 0;

  bool has(Capability capability) const;
  bool isValid() const;
};

enum class PatchResult : uint8_t { Ok, InvalidProfile, OutOfRange, Overlap, Full };

// The fixtures of a universe and their addresses.
class Patch {
 public:
  PatchResult add(const FixtureProfile& profile, DmxAddress address);

  size_t size() const { return count_; }

  // The index must be below size().
  const FixtureProfile& profile(size_t fixture) const { return entries_[fixture].profile; }
  DmxAddress address(size_t fixture) const { return entries_[fixture].address; }

  // Writes the channels of one fixture. Returns false for an unknown fixture.
  bool write(size_t fixture, const FixtureState& state, Universe& universe) const;

 private:
  struct Entry {
    FixtureProfile profile{};
    DmxAddress address = *DmxAddress::fromNumber(1);
  };
  std::array<Entry, kMaxFixtures> entries_{};
  size_t count_ = 0;
};

}  // namespace uniglow

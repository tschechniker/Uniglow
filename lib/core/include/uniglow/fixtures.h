// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "uniglow/dmx.h"
#include "uniglow/effects.h"
#include "uniglow/name.h"

namespace uniglow {

constexpr size_t kMaxFixtures = 64;  // each section counts as one
constexpr size_t kMaxSections = 16;  // per fixture
constexpr size_t kMaxFixtureChannels = 128;
constexpr size_t kMaxFixedChannels = 64;  // per fixture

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
  // What shapes the beam, see BeamRange.
  Zoom,
  Focus,
  Iris,
  Frost,
  GoboRotation,
  Prism,
  PrismRotation,
  ColorTemperature,
};
constexpr size_t kCapabilityCount = 20;
constexpr size_t kBeamCount = 8;

constexpr bool isBeam(Capability capability) { return capability >= Capability::Zoom; }

// Discrete capabilities have fixed steps. They switch instead of fading.
constexpr bool isDiscrete(Capability capability) {
  return (capability >= Capability::ColorWheel && capability <= Capability::Shutter) ||
         capability == Capability::Prism;
}

// They have a DMX value of their own to stop.
constexpr bool isRotation(Capability capability) {
  return capability == Capability::GoboRotation || capability == Capability::PrismRotation;
}

// No position is the normal one for all lights, so each fixture has its own.
constexpr bool hasOwnRest(Capability capability) {
  return capability == Capability::Zoom || capability == Capability::Focus ||
         capability == Capability::ColorTemperature;
}

// Light sources that a missing dimmer channel is emulated on.
constexpr bool isEmitter(Capability capability) {
  return capability >= Capability::Red && capability <= Capability::Uv;
}

constexpr bool isRgb(Capability capability) {
  return capability >= Capability::Red && capability <= Capability::Blue;
}

constexpr uint16_t kFullValue = 65535;
constexpr uint16_t kCenterValue = 32768;

// The state of one fixture, independent of its channel layout.
//  - Continuous capabilities use the full 16-bit range.
//  - ColorWheel and Gobo hold the raw DMX value (0..255) of the slot.
//  - Shutter is 0 (closed) or 1 (open), Prism is 0 (out) or 1 (in).
//  - From 0 to the highest value, the beam gets wider (Zoom, Iris), focuses
//    farther away, gets softer (Frost), rotates faster or gets colder.
// The default is dark, centered and with an open shutter and iris.
//
// The constructor is not constexpr on purpose. Otherwise, GCC unrolls it for
// each of the thousands of states in a show, which takes more than 300 KB of flash.
class FixtureState {
 public:
  FixtureState() {
    values_[static_cast<size_t>(Capability::Pan)] = kCenterValue;
    values_[static_cast<size_t>(Capability::Tilt)] = kCenterValue;
    values_[static_cast<size_t>(Capability::Shutter)] = 1;
    values_[static_cast<size_t>(Capability::Iris)] = kFullValue;
  }

  constexpr uint16_t get(Capability capability) const {
    return values_[static_cast<size_t>(capability)];
  }
  FixtureState& set(Capability capability, uint16_t value) {
    values_[static_cast<size_t>(capability)] = value;
    return *this;
  }
  bool operator==(const FixtureState& other) const { return values_ == other.values_; }

 private:
  std::array<uint16_t, kCapabilityCount> values_{};
};

// What a fixture or one of its sections can do.
class CapabilitySet {
 public:
  constexpr void add(Capability capability) { bits_ |= bit(capability); }
  constexpr bool has(Capability capability) const { return (bits_ & bit(capability)) != 0; }
  constexpr bool isEmpty() const { return bits_ == 0; }
  constexpr bool operator==(const CapabilitySet& other) const { return bits_ == other.bits_; }

 private:
  static constexpr uint32_t bit(Capability capability) {
    return uint32_t{1} << static_cast<unsigned>(capability);
  }
  uint32_t bits_ = 0;
};

// Maps one capability to a channel, or to two for 16-bit resolution. Offsets
// count from 0, relative to the start address of the fixture.
struct ChannelMapping {
  static constexpr int16_t kNoFine = -1;
  static constexpr uint8_t kShared = 0xFF;

  Capability capability = Capability::Dimmer;
  uint16_t offset = 0;
  int16_t fineOffset = kNoFine;
  // Counts from 0. A dimmer or shutter can also act on all sections.
  uint8_t section = 0;
  // Only for red, green and blue: a cyan, magenta or yellow filter that takes
  // this color away. The channel gets the opposite of the value.
  bool isFilter = false;
};

// A channel that always has the same raw DMX value, for example to choose the
// mode of a fixture. Scenes, master and blackout do not change it.
struct FixedChannel {
  uint16_t offset = 0;
  uint8_t value = 0;
};

// The raw DMX values of a dimmer. Some lights only dim in a part of the channel
// and start a strobe program in another one, which the flash limit would not
// cover. The dimmer never sends a value outside of this range, except for off.
struct DimmerRange {
  uint8_t off = 0;
  uint8_t low = 0;     // the darkest light
  uint8_t high = 255;  // the brightest light, may be less than low

  constexpr bool isFull() const { return off == 0 && low == 0 && high == 255; }
  // The value for a brightness in the full 16-bit range.
  uint8_t toDmx(uint16_t level) const;
  constexpr bool operator==(const DimmerRange& other) const {
    return off == other.off && low == other.low && high == other.high;
  }
};

// The raw DMX values between which a function of the beam works. Everything
// outside of them, for example a pulsing iris, is never sent.
struct BeamRange {
  uint8_t low = 0;     // narrow, near, closed, clear, slow, out or warm
  uint8_t high = 255;  // wide, far, open, soft, fast, in or cold, may be less than low
  uint8_t stop = 0;    // only for rotations
  uint16_t rest = 0;   // in the range of FixtureState, only with hasOwnRest()

  // The value with 16 bits. For those with 8, toDmx() is more precise than its
  // upper half.
  uint16_t toFineDmx(uint16_t value) const;
  uint8_t toDmx(uint16_t value) const;
};

// What most lights use. An iris is usually open at 0, and a filter for warm
// light is not in use there.
class BeamRanges {
 public:
  BeamRanges() {
    (*this)[Capability::Zoom].rest = kCenterValue;
    (*this)[Capability::Focus].rest = kCenterValue;
    (*this)[Capability::Iris] = {255, 0};
    (*this)[Capability::ColorTemperature] = {255, 0, 0, kFullValue};
  }
  // Only for functions of the beam.
  BeamRange& operator[](Capability capability) { return ranges_[index(capability)]; }
  const BeamRange& operator[](Capability capability) const {
    return ranges_[index(capability)];
  }

 private:
  static constexpr size_t index(Capability capability) {
    return static_cast<size_t>(capability) - static_cast<size_t>(Capability::Zoom);
  }
  std::array<BeamRange, kBeamCount> ranges_{};
};

constexpr size_t kMaxGobos = 16;
// So that the lists of all fixtures fit into one answer of the Api.
constexpr size_t kMaxGoboNameBytes = 24;

// A place on the gobo wheel. Scenes refer to it by name, so that the same scene
// fits lights with different wheels.
struct Gobo {
  Name name;
  uint8_t value = 0;  // raw DMX
};

// The channel layout of a fixture type. Its sections, for example the parts of
// an LED bar, are controlled like separate fixtures.
struct FixtureProfile {
  uint16_t footprint = 0;  // number of channels, including unused ones
  uint8_t sectionCount = 1;
  uint8_t mappingCount = 0;
  std::array<ChannelMapping, kMaxFixtureChannels> mappings{};
  uint8_t fixedCount = 0;
  std::array<FixedChannel, kMaxFixedChannels> fixedChannels{};
  // Raw DMX values, because manufacturers use different ranges. Strobe ranges
  // are deliberately not supported: they would bypass the flash limit.
  uint8_t shutterOpen = 255;
  uint8_t shutterClosed = 0;
  // Of all dimmer channels. Those with 16 bits need the full range.
  DimmerRange dimmer{};
  BeamRanges beam{};     // of all channels with the same function
  MotionRange motion{};  // only matters with pan or tilt
  // Only with a channel for the gobo. Each name appears once.
  uint8_t goboCount = 0;
  std::array<Gobo, kMaxGobos> gobos{};

  // A fixture without sections may have no function at all, for example a fog
  // machine that only a switch controls.
  bool isValid() const;
  // Includes a shared dimmer or shutter if the section has a light.
  CapabilitySet capabilities(size_t section = 0) const;
  // True if the section mixes its colors with cyan, magenta and yellow.
  bool hasFilters(size_t section) const;
  // The gobo with this name, or nullptr.
  const Gobo* findGobo(std::string_view name) const;
  // Dark, and the beam as it is without a scene.
  FixtureState restState() const;
};

enum class PatchResult : uint8_t { Ok, InvalidProfile, OutOfRange, Overlap, Full };

using FixtureStates = std::array<FixtureState, kMaxFixtures>;

// The fixtures of a universe and their addresses. Each fixture keeps its index
// until it is removed, so that scenes can refer to it.
//
// Every section has an index of its own, so that all others can treat it like a
// fixture. The index of the first section is also the one of the whole fixture.
class Patch {
 public:
  static constexpr size_t kNone = static_cast<size_t>(-1);

  // Uses the first free index.
  PatchResult add(const FixtureProfile& profile, DmxAddress address);

  // Adds or replaces the fixture with this index. Changes nothing on failure.
  // Sections keep their indexes. If there are fewer than before, the last ones
  // are removed.
  PatchResult set(size_t fixture, const FixtureProfile& profile, DmxAddress address);
  void remove(size_t fixture);  // with all its sections

  // Checks a fixture without adding it. An existing one at the index is ignored.
  PatchResult check(size_t fixture, const FixtureProfile& profile, DmxAddress address) const;

  // The first unused index, or kNone.
  size_t freeIndex() const;

  // One more than the highest used index. There may be gaps below.
  size_t size() const { return size_; }
  bool has(size_t fixture) const { return fixture < size_ && entries_[fixture].used; }

  // Only for existing fixtures. Sections return the values of their fixture.
  const FixtureProfile& profile(size_t fixture) const { return whole(fixture).profile; }
  DmxAddress address(size_t fixture) const { return whole(fixture).address; }

  // What this section can do.
  CapabilitySet capabilities(size_t fixture) const { return entries_[fixture].capabilities; }
  // Filters stay open in the dark, so that they do not move without a reason.
  bool hasFilters(size_t fixture) const { return entries_[fixture].hasFilters; }
  // The index of the whole fixture that the section belongs to.
  size_t fixtureOf(size_t section) const { return entries_[section].fixture; }
  // False for all sections but the first one.
  bool isFixture(size_t index) const { return has(index) && fixtureOf(index) == index; }
  // The index of a section, which counts from 0.
  size_t section(size_t fixture, size_t number) const { return whole(fixture).sections[number]; }

  // Writes the channels of one fixture with all its sections. The states have
  // the same index as the patch. Returns false for an unknown fixture.
  bool write(size_t fixture, const FixtureStates& states, Universe& universe) const;

 private:
  struct Entry {
    bool used = false;
    bool hasFilters = false;
    uint8_t fixture = 0;
    CapabilitySet capabilities;
    // Only for the first section.
    std::array<uint8_t, kMaxSections> sections{};
    FixtureProfile profile{};
    DmxAddress address = *DmxAddress::fromNumber(1);
  };
  const Entry& whole(size_t section) const { return entries_[entries_[section].fixture]; }
  void release(size_t index);

  std::array<Entry, kMaxFixtures> entries_{};
  size_t size_ = 0;
};

}  // namespace uniglow

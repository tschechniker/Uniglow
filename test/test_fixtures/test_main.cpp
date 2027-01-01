// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include "uniglow/fixtures.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static DmxAddress at(uint32_t number) { return *DmxAddress::fromNumber(number); }

static FixtureProfile makeProfile(uint16_t footprint, std::initializer_list<ChannelMapping> list) {
  FixtureProfile profile;
  profile.footprint = footprint;
  for (const auto& mapping : list) profile.mappings[profile.mappingCount++] = mapping;
  return profile;
}

// Only one fixture has another state than the default.
static bool write(const Patch& patch, size_t fixture, const FixtureState& state,
                  Universe& universe) {
  FixtureStates states;
  states[fixture] = state;
  return patch.write(fixture, states, universe);
}

static const FixtureProfile kRgb =
    makeProfile(3, {{Capability::Red, 0}, {Capability::Green, 1}, {Capability::Blue, 2}});
static const FixtureProfile kDimmer = makeProfile(1, {{Capability::Dimmer, 0}});

// Sections with RGB each, and optionally a shared dimmer or shutter in front.
static FixtureProfile makeBar(uint8_t sections, std::initializer_list<Capability> shared = {}) {
  FixtureProfile bar;
  bar.sectionCount = sections;
  const auto add = [&](Capability capability, uint8_t section) {
    bar.mappings[bar.mappingCount++] = {capability, bar.footprint++, ChannelMapping::kNoFine,
                                        section};
  };
  for (const Capability capability : shared) add(capability, ChannelMapping::kShared);
  for (uint8_t i = 0; i < sections; ++i) {
    for (const Capability color : {Capability::Red, Capability::Green, Capability::Blue}) {
      add(color, i);
    }
  }
  return bar;
}

static void test_state_defaults_are_dark_centered_and_open() {
  const FixtureState state;
  TEST_ASSERT_EQUAL_UINT16(0, state.get(Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(kCenterValue, state.get(Capability::Pan));
  TEST_ASSERT_EQUAL_UINT16(kCenterValue, state.get(Capability::Tilt));
  TEST_ASSERT_EQUAL_UINT16(1, state.get(Capability::Shutter));
}

static void test_capability_groups() {
  TEST_ASSERT_TRUE(isDiscrete(Capability::ColorWheel));
  TEST_ASSERT_TRUE(isDiscrete(Capability::Gobo));
  TEST_ASSERT_TRUE(isDiscrete(Capability::Shutter));
  TEST_ASSERT_FALSE(isDiscrete(Capability::Tilt));
  TEST_ASSERT_TRUE(isEmitter(Capability::Red));
  TEST_ASSERT_TRUE(isEmitter(Capability::Uv));
  TEST_ASSERT_FALSE(isEmitter(Capability::Dimmer));
  TEST_ASSERT_FALSE(isEmitter(Capability::Pan));
}

static void test_profile_has() {
  TEST_ASSERT_TRUE(kRgb.capabilities().has(Capability::Blue));
  TEST_ASSERT_FALSE(kRgb.capabilities().has(Capability::Dimmer));
}

static void test_profile_validation() {
  TEST_ASSERT_TRUE(kRgb.isValid());
  TEST_ASSERT_TRUE(makeProfile(2, {{Capability::Pan, 0, 1}}).isValid());
  TEST_ASSERT_TRUE(makeProfile(512, {{Capability::Dimmer, 511}}).isValid());

  TEST_ASSERT_FALSE(FixtureProfile{}.isValid());
  TEST_ASSERT_TRUE(makeProfile(3, {}).isValid());  // only for switches
  TEST_ASSERT_TRUE(makeProfile(3, {}).capabilities().isEmpty());
  TEST_ASSERT_FALSE(kRgb.capabilities().isEmpty());
  TEST_ASSERT_FALSE(makeProfile(513, {{Capability::Dimmer, 0}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(1, {{Capability::Dimmer, 1}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Pan, 0, 2}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Pan, 0, 0}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Pan, 0, -2}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Gobo, 0, 1}}).isValid());
  // The same capability twice, and the same channel twice.
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Red, 0}, {Capability::Red, 1}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(2, {{Capability::Red, 0}, {Capability::Blue, 0}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(3, {{Capability::Pan, 0, 1}, {Capability::Tilt, 1}}).isValid());
  TEST_ASSERT_FALSE(makeProfile(3, {{Capability::Pan, 0}, {Capability::Tilt, 1, 0}}).isValid());

  FixtureProfile tooMany = kRgb;
  tooMany.mappingCount = kMaxFixtureChannels + 1;
  TEST_ASSERT_FALSE(tooMany.isValid());
}

static void test_patch_accepts_first_and_last_channel() {
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(1)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(512)));

  Universe universe;
  const FixtureState full = FixtureState().set(Capability::Dimmer, kFullValue);
  TEST_ASSERT_TRUE(write(patch, 0, full, universe));
  TEST_ASSERT_TRUE(write(patch, 1, full, universe));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(1));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(510));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(511));
}

static void test_patch_rejects_fixtures_beyond_channel_512() {
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::OutOfRange, patch.add(kRgb, at(511)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kRgb, at(510)));
  TEST_ASSERT_EQUAL_UINT32(1, patch.size());
}

static void test_patch_rejects_overlapping_fixtures() {
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kRgb, at(10)));  // 10..12
  TEST_ASSERT_EQUAL(PatchResult::Overlap, patch.add(kRgb, at(8)));
  TEST_ASSERT_EQUAL(PatchResult::Overlap, patch.add(kRgb, at(10)));
  TEST_ASSERT_EQUAL(PatchResult::Overlap, patch.add(kRgb, at(12)));
  TEST_ASSERT_EQUAL(PatchResult::Overlap, patch.add(kDimmer, at(11)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kRgb, at(7)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kRgb, at(13)));
  TEST_ASSERT_EQUAL_UINT32(3, patch.size());
}

static void test_patch_rejects_invalid_profile_and_too_many_fixtures() {
  static const FixtureProfile invalid;
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::InvalidProfile, patch.add(invalid, at(1)));
  for (uint32_t i = 0; i < kMaxFixtures; ++i) {
    TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(i + 1)));
  }
  TEST_ASSERT_EQUAL(PatchResult::Full, patch.add(kDimmer, at(500)));
}

static void test_write_16_bit_values() {
  static const FixtureProfile moving =
      makeProfile(4, {{Capability::Pan, 0, 1}, {Capability::Tilt, 2, 3}});
  Patch patch;
  patch.add(moving, at(509));  // tilt fine is channel 512
  Universe universe;
  const FixtureState state =
      FixtureState().set(Capability::Pan, 0x1234).set(Capability::Tilt, 0xFFFE);
  TEST_ASSERT_TRUE(write(patch, 0, state, universe));
  TEST_ASSERT_EQUAL_HEX8(0x12, universe.get(508));
  TEST_ASSERT_EQUAL_HEX8(0x34, universe.get(509));
  TEST_ASSERT_EQUAL_HEX8(0xFF, universe.get(510));
  TEST_ASSERT_EQUAL_HEX8(0xFE, universe.get(511));
}

static void test_write_8_bit_pan_uses_the_coarse_value() {
  static const FixtureProfile moving = makeProfile(1, {{Capability::Pan, 0}});
  Patch patch;
  patch.add(moving, at(1));
  Universe universe;
  write(patch, 0, FixtureState().set(Capability::Pan, 0x12FF), universe);
  TEST_ASSERT_EQUAL_HEX8(0x12, universe.get(0));
}

static void test_write_scales_emitters_without_dimmer_channel() {
  Patch patch;
  patch.add(kRgb, at(1));
  Universe universe;
  FixtureState state = FixtureState().set(Capability::Red, kFullValue);
  write(patch, 0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));  // dimmer is 0

  state.set(Capability::Dimmer, 0x8000);
  write(patch, 0, state, universe);
  TEST_ASSERT_EQUAL_HEX8(0x80, universe.get(0));

  state.set(Capability::Dimmer, kFullValue);
  write(patch, 0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(0));
}

static void test_write_keeps_emitters_with_dimmer_channel() {
  static const FixtureProfile rgbd = makeProfile(2, {{Capability::Dimmer, 0}, {Capability::Red, 1}});
  Patch patch;
  patch.add(rgbd, at(1));
  Universe universe;
  write(patch, 0, FixtureState().set(Capability::Red, kFullValue), universe);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(1));
}

static void test_write_discrete_channels() {
  static const FixtureProfile spot = [] {
    FixtureProfile profile = makeProfile(
        3, {{Capability::ColorWheel, 0}, {Capability::Gobo, 1}, {Capability::Shutter, 2}});
    profile.shutterOpen = 32;
    profile.shutterClosed = 4;
    return profile;
  }();
  Patch patch;
  patch.add(spot, at(1));
  Universe universe;
  FixtureState state = FixtureState().set(Capability::ColorWheel, 77).set(Capability::Gobo, 88);
  write(patch, 0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(77, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(88, universe.get(1));
  TEST_ASSERT_EQUAL_UINT8(32, universe.get(2));
  write(patch, 0, state.set(Capability::Shutter, 0), universe);
  TEST_ASSERT_EQUAL_UINT8(4, universe.get(2));
}

static FixtureProfile withFixed(FixtureProfile profile, std::initializer_list<FixedChannel> list) {
  for (const auto& fixed : list) profile.fixedChannels[profile.fixedCount++] = fixed;
  return profile;
}

static ChannelMapping filter(Capability color, uint16_t offset, int16_t fine = -1,
                             uint8_t section = 0) {
  return {color, offset, fine, section, true};
}
static const FixtureProfile kCmy = makeProfile(
    3, {filter(Capability::Red, 0), filter(Capability::Green, 1), filter(Capability::Blue, 2)});

static void test_filter_validation() {
  TEST_ASSERT_TRUE(kCmy.isValid());
  TEST_ASSERT_TRUE(kCmy.hasFilters(0));
  TEST_ASSERT_FALSE(kRgb.hasFilters(0));
  TEST_ASSERT_TRUE(kCmy.capabilities().has(Capability::Red));
  TEST_ASSERT_FALSE(makeProfile(1, {filter(Capability::White, 0)}).isValid());
  TEST_ASSERT_FALSE(makeProfile(1, {filter(Capability::Dimmer, 0)}).isValid());
  // Not together with colored light, except in another section.
  TEST_ASSERT_FALSE(
      makeProfile(2, {{Capability::Red, 0}, filter(Capability::Green, 1)}).isValid());
  TEST_ASSERT_TRUE(
      makeProfile(2, {{Capability::White, 0}, filter(Capability::Green, 1)}).isValid());
  FixtureProfile both = makeProfile(2, {{Capability::Red, 0}, filter(Capability::Red, 1, -1, 1)});
  both.sectionCount = 2;
  TEST_ASSERT_TRUE(both.isValid());
  Patch patch;
  patch.add(both, at(1));
  TEST_ASSERT_FALSE(patch.hasFilters(0));
  TEST_ASSERT_TRUE(patch.hasFilters(1));
}

static void expectFilters(const Universe& universe, size_t first, uint8_t cyan, uint8_t magenta,
                          uint8_t yellow) {
  TEST_ASSERT_EQUAL_UINT8(cyan, universe.get(first));
  TEST_ASSERT_EQUAL_UINT8(magenta, universe.get(first + 1));
  TEST_ASSERT_EQUAL_UINT8(yellow, universe.get(first + 2));
}

static FixtureState colored(uint16_t red, uint16_t green, uint16_t blue, uint16_t dimmer) {
  return FixtureState()
      .set(Capability::Red, red)
      .set(Capability::Green, green)
      .set(Capability::Blue, blue)
      .set(Capability::Dimmer, dimmer);
}

static void test_write_filters() {
  FixtureProfile profile = kCmy;
  profile.footprint = 4;
  profile.mappings[profile.mappingCount++] = {Capability::Dimmer, 3};
  Patch patch;
  patch.add(profile, at(509));  // up to channel 512
  Universe universe;
  write(patch, 0, colored(kFullValue, kFullValue, kFullValue, kFullValue), universe);
  expectFilters(universe, 508, 0, 0, 0);  // white
  write(patch, 0, colored(kFullValue, 0, 0, 1000), universe);
  expectFilters(universe, 508, 0, 255, 255);  // red, the dimmer is a channel of its own
  TEST_ASSERT_EQUAL_UINT8(3, universe.get(511));
  write(patch, 0, colored(0, kFullValue, 0x8000, 0), universe);
  expectFilters(universe, 508, 255, 0, 127);
}

static void test_write_16_bit_filters() {
  Patch patch;
  patch.add(makeProfile(2, {filter(Capability::Red, 0, 1)}), at(1));
  Universe universe;
  for (const uint32_t red : {0U, 1U, 255U, 256U, 0x1234U, 65534U, 65535U}) {
    write(patch, 0, colored(static_cast<uint16_t>(red), 0, 0, kFullValue), universe);
    TEST_ASSERT_EQUAL_UINT32(65535 - red, universe.get(0) * 256U + universe.get(1));
  }
}

static void test_filters_replace_a_missing_dimmer() {
  Patch patch;
  patch.add(kCmy, at(1));
  Universe universe;
  write(patch, 0, colored(kFullValue, 0, 0, 0x8000), universe);
  expectFilters(universe, 0, 127, 255, 255);
  write(patch, 0, colored(kFullValue, 0, 0, 0), universe);
  expectFilters(universe, 0, 255, 255, 255);
}

static void test_filters_rest_behind_a_closed_shutter() {
  FixtureProfile profile = kCmy;
  profile.footprint = 4;
  profile.mappings[profile.mappingCount++] = {Capability::Shutter, 3};
  Patch patch;
  patch.add(profile, at(1));
  Universe universe;
  write(patch, 0, colored(kFullValue, 0, 0, 0).set(Capability::Shutter, 0), universe);
  expectFilters(universe, 0, 0, 255, 255);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(3));
  write(patch, 0, colored(kFullValue, 0, 0, 0), universe);
  expectFilters(universe, 0, 255, 255, 255);  // open, so the filters must make it dark
}

static void test_sections_with_filters() {
  for (const Capability shared : {Capability::Dimmer, Capability::Shutter}) {
    FixtureProfile bar = makeBar(2, {shared});
    for (size_t i = 1; i < bar.mappingCount; ++i) bar.mappings[i].isFilter = true;
    Patch patch;
    TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(bar, at(1)));
    Universe universe;
    FixtureStates states;
    states[0] = colored(kFullValue, 0, 0, kFullValue);
    states[1] = colored(kFullValue, 0, 0, 0).set(Capability::Shutter, 0);
    patch.write(0, states, universe);
    TEST_ASSERT_EQUAL_UINT8(255, universe.get(0));
    expectFilters(universe, 1, 0, 255, 255);
    expectFilters(universe, 4, 255, 255, 255);  // dark next to a bright one
    states[0].set(Capability::Dimmer, 0).set(Capability::Shutter, 0);
    patch.write(0, states, universe);
    TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));
    expectFilters(universe, 1, 0, 255, 255);
    expectFilters(universe, 4, 0, 255, 255);
  }
}

static void test_beam_validation() {
  TEST_ASSERT_TRUE(isDiscrete(Capability::Prism));
  for (size_t i = static_cast<size_t>(Capability::Zoom); i < kCapabilityCount; ++i) {
    const auto function = static_cast<Capability>(i);
    TEST_ASSERT_TRUE(isBeam(function));
    TEST_ASSERT_TRUE(makeProfile(1, {{function, 0}}).isValid());
    // Only these two are so sensitive that 8 bits are not enough.
    const bool isPrecise = function == Capability::Zoom || function == Capability::Focus;
    TEST_ASSERT_TRUE(makeProfile(2, {{function, 0, 1}}).isValid() == isPrecise);
    // Each section has its own, like pan and tilt.
    FixtureProfile bar = makeBar(2, {function});
    TEST_ASSERT_FALSE(bar.isValid());
    bar.mappings[0].section = 1;
    TEST_ASSERT_TRUE(bar.isValid());
  }
  TEST_ASSERT_FALSE(isBeam(Capability::Shutter));
}

static void test_beam_range() {
  const BeamRange full;
  for (uint32_t i = 0; i <= 65535; ++i) {
    TEST_ASSERT_EQUAL_UINT16(i, full.toFineDmx(static_cast<uint16_t>(i)));
  }
  const BeamRange part{10, 120};
  const BeamRange reversed{120, 10};
  uint8_t last = 10;
  for (uint32_t i = 0; i <= 65535; ++i) {
    const auto value = static_cast<uint16_t>(i);
    const uint8_t dmx = part.toDmx(value);
    TEST_ASSERT_TRUE(dmx >= last && dmx <= 120);
    last = dmx;
    TEST_ASSERT_TRUE(reversed.toDmx(value) >= 10 && reversed.toDmx(value) <= 120);
  }
  TEST_ASSERT_EQUAL_UINT8(120, last);
  TEST_ASSERT_EQUAL_UINT8(120, reversed.toDmx(0));
  TEST_ASSERT_EQUAL_UINT8(65, reversed.toDmx(kCenterValue));
  TEST_ASSERT_EQUAL_UINT8(10, reversed.toDmx(kFullValue));
  TEST_ASSERT_EQUAL_HEX16(120 * 257, reversed.toFineDmx(0));
  TEST_ASSERT_EQUAL_HEX16(10 * 257, reversed.toFineDmx(kFullValue));
  TEST_ASSERT_EQUAL_UINT8(7, (BeamRange{7, 7}).toDmx(12345));
}

static void test_write_beam() {
  FixtureProfile profile = makeProfile(10, {{Capability::Zoom, 0, 1},
                                            {Capability::Focus, 2},
                                            {Capability::Iris, 3},
                                            {Capability::Frost, 4},
                                            {Capability::GoboRotation, 5},
                                            {Capability::Prism, 6},
                                            {Capability::PrismRotation, 7},
                                            {Capability::ColorTemperature, 8},
                                            {Capability::Gobo, 9}});
  profile.beam[Capability::Zoom] = {200, 100, 0, kCenterValue};
  profile.beam[Capability::Frost] = {5, 90};
  profile.beam[Capability::GoboRotation] = {10, 120, 3};
  profile.beam[Capability::Prism] = {2, 130};
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(profile, at(503)));  // up to channel 512
  Universe universe;
  const auto expect = [&](std::initializer_list<int> values) {
    size_t i = 502;
    for (const int value : values) TEST_ASSERT_EQUAL_UINT8(value, universe.get(i++));
  };
  // Open, clear, still and cold, zoom and focus in the middle.
  write(patch, 0, profile.restState(), universe);
  expect({150, 150, 128, 0, 5, 3, 2, 0, 0, 0});
  write(patch, 0,
        FixtureState()
            .set(Capability::Zoom, kFullValue)
            .set(Capability::Focus, kFullValue)
            .set(Capability::Iris, 0)
            .set(Capability::Frost, kFullValue)
            .set(Capability::GoboRotation, kFullValue)
            .set(Capability::Prism, 1)
            .set(Capability::PrismRotation, kFullValue)
            .set(Capability::ColorTemperature, 0)
            .set(Capability::Gobo, 77),
        universe);
  expect({100, 100, 255, 255, 90, 120, 130, 255, 255, 77});
  write(patch, 0, FixtureState().set(Capability::GoboRotation, 1), universe);
  TEST_ASSERT_EQUAL_UINT8(10, universe.get(507));  // slow, but not stopped
}

static void test_dimmer_range() {
  const DimmerRange full;
  TEST_ASSERT_TRUE(full.isFull());
  const DimmerRange part{0, 8, 134};
  const DimmerRange reversed{200, 134, 8};
  for (uint32_t level = 0; level <= kFullValue; ++level) {
    const auto value = static_cast<uint16_t>(level);
    TEST_ASSERT_EQUAL_UINT8(level >> 8, full.toDmx(value));
    if (level < 256) {
      TEST_ASSERT_EQUAL_UINT8(0, part.toDmx(value));
      TEST_ASSERT_EQUAL_UINT8(200, reversed.toDmx(value));
      continue;
    }
    const uint8_t dmx = part.toDmx(value);
    TEST_ASSERT_TRUE(dmx >= 8 && dmx <= 134);
    TEST_ASSERT_EQUAL_UINT8(142 - dmx, reversed.toDmx(value));
    TEST_ASSERT_TRUE(dmx >= part.toDmx(static_cast<uint16_t>(level - 1)));
  }
  TEST_ASSERT_EQUAL_UINT8(8, part.toDmx(256));
  TEST_ASSERT_EQUAL_UINT8(134, part.toDmx(kFullValue));
  // A lamp that is only on or off.
  const DimmerRange lamp{0, 255, 255};
  TEST_ASSERT_EQUAL_UINT8(0, lamp.toDmx(0));
  TEST_ASSERT_EQUAL_UINT8(255, lamp.toDmx(256));
}

static void test_dimmer_range_needs_8_bits() {
  FixtureProfile profile = makeProfile(4, {{Capability::Dimmer, 0, 1}, {Capability::Pan, 2, 3}});
  TEST_ASSERT_TRUE(profile.isValid());
  profile.dimmer = {0, 8, 134};
  TEST_ASSERT_FALSE(profile.isValid());
  profile.mappings[0].fineOffset = ChannelMapping::kNoFine;
  TEST_ASSERT_TRUE(profile.isValid());  // pan may still have 16 bits
}

static void test_write_dimmer_range() {
  FixtureProfile profile = makeProfile(2, {{Capability::Red, 0}, {Capability::Dimmer, 1}});
  profile.dimmer = {3, 8, 134};
  Patch patch;
  patch.add(profile, at(511));
  Universe universe;
  FixtureState state = FixtureState().set(Capability::Red, kFullValue);
  write(patch, 0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(510));
  TEST_ASSERT_EQUAL_UINT8(3, universe.get(511));
  write(patch, 0, state.set(Capability::Dimmer, kFullValue), universe);
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(510));
  TEST_ASSERT_EQUAL_UINT8(134, universe.get(511));
}

static void test_shared_dimmer_has_a_range() {
  FixtureProfile bar = makeBar(2, {Capability::Dimmer});
  bar.dimmer = {0, 8, 134};
  Patch patch;
  patch.add(bar, at(1));
  Universe universe;
  FixtureStates states;
  patch.write(0, states, universe);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));
  for (size_t i = 0; i < 2; ++i) states[i].set(Capability::Red, kFullValue);
  states[0].set(Capability::Dimmer, kFullValue);
  states[1].set(Capability::Dimmer, kFullValue / 2);
  patch.write(0, states, universe);
  TEST_ASSERT_EQUAL_UINT8(134, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(1));
  TEST_ASSERT_EQUAL_UINT8(127, universe.get(4));
}

static void test_fixed_channel_validation() {
  const FixtureProfile base = makeProfile(4, {{Capability::Dimmer, 0}, {Capability::Pan, 1, 2}});
  TEST_ASSERT_TRUE(withFixed(base, {{3, 255}}).isValid());
  TEST_ASSERT_FALSE(withFixed(base, {{4, 1}}).isValid());          // outside
  TEST_ASSERT_FALSE(withFixed(base, {{0, 1}}).isValid());          // same as the dimmer
  TEST_ASSERT_FALSE(withFixed(base, {{2, 1}}).isValid());          // same as pan fine
  TEST_ASSERT_FALSE(withFixed(base, {{3, 1}, {3, 1}}).isValid());  // twice
  // Without a function, there is nothing to control.
  TEST_ASSERT_TRUE(withFixed(makeProfile(1, {}), {{0, 1}}).isValid());

  FixtureProfile full = makeProfile(512, {{Capability::Dimmer, 511}});
  for (uint16_t i = 0; i < kMaxFixedChannels; ++i) full = withFixed(full, {{i, 1}});
  TEST_ASSERT_TRUE(full.isValid());
  ++full.fixedCount;
  TEST_ASSERT_FALSE(full.isValid());
}

static void test_write_fixed_channels() {
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok,
                    patch.add(withFixed(makeProfile(2, {{Capability::Dimmer, 1}}), {{0, 7}}), at(1)));
  TEST_ASSERT_EQUAL(
      PatchResult::Ok,
      patch.add(withFixed(makeProfile(3, {{Capability::Red, 0}}), {{2, 255}, {1, 0}}), at(510)));
  Universe universe;
  universe.set(510, 99);  // a fixed 0 is written as well
  write(patch, 0, FixtureState(), universe);
  write(patch, 1, FixtureState(), universe);
  TEST_ASSERT_EQUAL_UINT8(7, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(1));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(510));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(511));
}

static void test_section_validation() {
  TEST_ASSERT_TRUE(makeBar(kMaxSections, {Capability::Dimmer, Capability::Shutter}).isValid());
  TEST_ASSERT_FALSE(makeBar(kMaxSections + 1).isValid());
  FixtureProfile bar = makeBar(2, {Capability::Dimmer});
  bar.sectionCount = 0;
  TEST_ASSERT_FALSE(bar.isValid());
  bar.sectionCount = 1;  // the channels of the second one do not belong anywhere
  TEST_ASSERT_FALSE(bar.isValid());
  bar.sectionCount = 3;  // without a channel
  TEST_ASSERT_FALSE(bar.isValid());
  // Only a dimmer and a shutter can be shared, and only among several.
  TEST_ASSERT_FALSE(makeBar(2, {Capability::White}).isValid());
  TEST_ASSERT_FALSE(makeBar(2, {Capability::Dimmer, Capability::Dimmer}).isValid());
  TEST_ASSERT_FALSE(makeBar(1, {Capability::Dimmer}).isValid());
  bar = makeBar(2);
  bar.mappings[3].capability = Capability::Green;  // twice in the second section
  TEST_ASSERT_FALSE(bar.isValid());
  bar = makeBar(2);
  bar.mappings[3].offset = 0;  // the same channel in two sections
  TEST_ASSERT_FALSE(bar.isValid());
}

static void test_section_capabilities() {
  FixtureProfile bar = makeBar(2, {Capability::Dimmer});
  bar.mappings[bar.mappingCount++] = {Capability::Tilt, bar.footprint++, ChannelMapping::kNoFine,
                                      static_cast<uint8_t>(bar.sectionCount++)};
  TEST_ASSERT_TRUE(bar.isValid());
  TEST_ASSERT_TRUE(bar.capabilities(1).has(Capability::Dimmer));
  TEST_ASSERT_TRUE(bar.capabilities(1).has(Capability::Blue));
  TEST_ASSERT_FALSE(bar.capabilities(1).has(Capability::Tilt));
  // The part that only moves has nothing to dim.
  TEST_ASSERT_TRUE(bar.capabilities(2).has(Capability::Tilt));
  TEST_ASSERT_FALSE(bar.capabilities(2).has(Capability::Dimmer));
}

static void test_sections_have_their_own_indexes() {
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(1)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(makeBar(4), at(10)));  // 10..21
  TEST_ASSERT_EQUAL_size_t(5, patch.size());
  TEST_ASSERT_EQUAL(PatchResult::Overlap, patch.add(kDimmer, at(21)));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(22)));
  TEST_ASSERT_TRUE(patch.isFixture(1));
  for (size_t i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL_size_t(1 + i, patch.section(1, i));
    TEST_ASSERT_EQUAL_size_t(1, patch.fixtureOf(1 + i));
    TEST_ASSERT_EQUAL_UINT16(10, patch.address(1 + i).number());
    TEST_ASSERT_EQUAL_UINT8(4, patch.profile(1 + i).sectionCount);
  }
  TEST_ASSERT_FALSE(patch.isFixture(2));
  // A section cannot become another fixture.
  TEST_ASSERT_EQUAL(PatchResult::Full, patch.set(2, kDimmer, at(100)));

  // Fewer sections, then more: the others keep their indexes.
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.set(1, makeBar(2), at(10)));
  TEST_ASSERT_FALSE(patch.has(3));
  TEST_ASSERT_FALSE(patch.has(4));
  TEST_ASSERT_TRUE(patch.has(5));
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(kDimmer, at(100)));  // takes 3
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.set(1, makeBar(4), at(10)));
  TEST_ASSERT_EQUAL_size_t(2, patch.section(1, 1));
  TEST_ASSERT_EQUAL_size_t(4, patch.section(1, 2));
  TEST_ASSERT_EQUAL_size_t(6, patch.section(1, 3));
  patch.remove(4);  // a section stands for the whole fixture
  TEST_ASSERT_FALSE(patch.has(1));
  TEST_ASSERT_FALSE(patch.has(2));
  TEST_ASSERT_EQUAL_size_t(6, patch.size());
}

static void test_sections_count_towards_the_limit() {
  Patch patch;
  for (uint32_t i = 0; i < kMaxFixtures - 3; ++i) patch.add(kDimmer, at(i + 1));
  TEST_ASSERT_EQUAL(PatchResult::Full, patch.add(makeBar(4), at(500)));
  TEST_ASSERT_EQUAL_size_t(kMaxFixtures - 3, patch.size());
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(makeBar(3), at(504)));  // up to channel 512
  // The own sections are free for a replacement.
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.set(kMaxFixtures - 3, makeBar(3), at(504)));
  TEST_ASSERT_EQUAL(PatchResult::Full, patch.set(kMaxFixtures - 3, makeBar(4), at(400)));
}

static FixtureState redAt(uint16_t dimmer) {
  return FixtureState().set(Capability::Red, kFullValue).set(Capability::Dimmer, dimmer);
}

static void test_write_sections_without_a_shared_dimmer() {
  Patch patch;
  patch.add(makeBar(2), at(507));
  FixtureStates states;
  states[0] = redAt(0x8000);
  states[1] = redAt(kFullValue).set(Capability::Blue, 0x4000);
  Universe universe;
  TEST_ASSERT_TRUE(patch.write(0, states, universe));
  TEST_ASSERT_FALSE(patch.write(1, states, universe));
  TEST_ASSERT_EQUAL_HEX8(0x80, universe.get(506));
  TEST_ASSERT_EQUAL_HEX8(0xFF, universe.get(509));
  TEST_ASSERT_EQUAL_HEX8(0x40, universe.get(511));
}

static void test_shared_dimmer_follows_the_brightest_section() {
  Patch patch;
  patch.add(makeBar(3, {Capability::Dimmer}), at(1));
  FixtureStates states;
  Universe universe;
  const auto check = [&](uint8_t dimmer, uint8_t a, uint8_t b, uint8_t c) {
    patch.write(0, states, universe);
    TEST_ASSERT_EQUAL_HEX8(dimmer, universe.get(0));
    TEST_ASSERT_EQUAL_HEX8(a, universe.get(1));
    TEST_ASSERT_EQUAL_HEX8(b, universe.get(4));
    TEST_ASSERT_EQUAL_HEX8(c, universe.get(7));
  };
  states[0] = states[1] = states[2] = redAt(0);
  check(0, 0, 0, 0);
  // Together, only the dimmer changes.
  states[0] = states[1] = states[2] = redAt(0x4000);
  check(0x40, 0xFF, 0xFF, 0xFF);
  states[1] = redAt(0x8000);
  states[2] = redAt(0);
  check(0x80, 0x7F, 0xFF, 0);
  states[1] = redAt(kFullValue);
  check(0xFF, 0x40, 0xFF, 0);
}

static void test_shared_and_own_dimmer() {
  FixtureProfile bar = makeBar(2, {Capability::Dimmer});
  bar.mappings[bar.mappingCount++] = {Capability::Dimmer, bar.footprint++, 0, 0};
  bar.mappings[bar.mappingCount - 1].fineOffset = ChannelMapping::kNoFine;
  Patch patch;
  TEST_ASSERT_EQUAL(PatchResult::Ok, patch.add(bar, at(1)));
  FixtureStates states;
  states[0] = redAt(0x4000);
  states[1] = redAt(0x8000);
  Universe universe;
  patch.write(0, states, universe);
  TEST_ASSERT_EQUAL_HEX8(0x80, universe.get(0));
  TEST_ASSERT_EQUAL_HEX8(0xFF, universe.get(1));  // the own dimmer does it instead
  TEST_ASSERT_EQUAL_HEX8(0xFF, universe.get(4));
  TEST_ASSERT_EQUAL_HEX8(0x7F, universe.get(7));
}

static void test_shared_shutter_is_open_for_one_section() {
  for (const bool withDimmer : {false, true}) {
    Patch patch;
    patch.add(withDimmer ? makeBar(2, {Capability::Shutter, Capability::Dimmer})
                         : makeBar(2, {Capability::Shutter}),
              at(1));
    const size_t first = withDimmer ? 2 : 1;
    FixtureStates states;
    states[0] = redAt(kFullValue).set(Capability::Shutter, 0);
    states[1] = redAt(0x8000);
    Universe universe;
    patch.write(0, states, universe);
    TEST_ASSERT_EQUAL_HEX8(255, universe.get(0));
    TEST_ASSERT_EQUAL_HEX8(0, universe.get(first));
    TEST_ASSERT_EQUAL_HEX8(withDimmer ? 0xFF : 0x80, universe.get(first + 3));
    states[1].set(Capability::Shutter, 0);
    patch.write(0, states, universe);
    TEST_ASSERT_EQUAL_HEX8(0, universe.get(0));
    TEST_ASSERT_EQUAL_HEX8(0, universe.get(first + 3));
  }
}

static void test_write_unknown_fixture() {
  const Patch patch;
  Universe universe;
  TEST_ASSERT_FALSE(write(patch, 0, FixtureState(), universe));
}

static void test_fixtures_keep_their_index() {
  FixtureProfile profile;
  profile.footprint = 1;
  profile.mappingCount = 1;
  profile.mappings[0] = {Capability::Dimmer, 0};
  const auto at = [](uint32_t number) { return *DmxAddress::fromNumber(number); };
  Patch patch;
  for (uint32_t i = 1; i <= 3; ++i) TEST_ASSERT_TRUE(patch.add(profile, at(i)) == PatchResult::Ok);
  patch.remove(1);
  TEST_ASSERT_EQUAL_size_t(3, patch.size());
  TEST_ASSERT_FALSE(patch.has(1));
  TEST_ASSERT_TRUE(patch.has(2));
  TEST_ASSERT_EQUAL_UINT16(3, patch.address(2).number());
  TEST_ASSERT_EQUAL_size_t(1, patch.freeIndex());
  Universe universe;
  TEST_ASSERT_FALSE(write(patch, 1, FixtureState(), universe));

  TEST_ASSERT_TRUE(patch.add(profile, at(512)) == PatchResult::Ok);
  TEST_ASSERT_EQUAL_UINT16(512, patch.address(1).number());
  patch.remove(2);
  patch.remove(2);
  patch.remove(99);
  TEST_ASSERT_EQUAL_size_t(2, patch.size());
  patch.remove(1);
  patch.remove(0);
  TEST_ASSERT_EQUAL_size_t(0, patch.size());
}

static void test_fixture_can_be_replaced() {
  FixtureProfile profile;
  profile.footprint = 4;
  profile.mappingCount = 1;
  profile.mappings[0] = {Capability::Dimmer, 0};
  const auto at = [](uint32_t number) { return *DmxAddress::fromNumber(number); };
  Patch patch;
  patch.add(profile, at(1));
  patch.add(profile, at(5));
  // Overlaps only with its own old position.
  TEST_ASSERT_TRUE(patch.set(1, profile, at(7)) == PatchResult::Ok);
  TEST_ASSERT_TRUE(patch.set(1, profile, at(4)) == PatchResult::Overlap);
  TEST_ASSERT_TRUE(patch.set(1, profile, at(510)) == PatchResult::OutOfRange);
  TEST_ASSERT_TRUE(patch.set(kMaxFixtures, profile, at(20)) == PatchResult::Full);
  TEST_ASSERT_EQUAL_UINT16(7, patch.address(1).number());
  TEST_ASSERT_TRUE(patch.set(1, profile, at(509)) == PatchResult::Ok);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_state_defaults_are_dark_centered_and_open);
  RUN_TEST(test_capability_groups);
  RUN_TEST(test_profile_has);
  RUN_TEST(test_profile_validation);
  RUN_TEST(test_patch_accepts_first_and_last_channel);
  RUN_TEST(test_patch_rejects_fixtures_beyond_channel_512);
  RUN_TEST(test_patch_rejects_overlapping_fixtures);
  RUN_TEST(test_patch_rejects_invalid_profile_and_too_many_fixtures);
  RUN_TEST(test_write_16_bit_values);
  RUN_TEST(test_write_8_bit_pan_uses_the_coarse_value);
  RUN_TEST(test_write_scales_emitters_without_dimmer_channel);
  RUN_TEST(test_write_keeps_emitters_with_dimmer_channel);
  RUN_TEST(test_write_discrete_channels);
  RUN_TEST(test_filter_validation);
  RUN_TEST(test_write_filters);
  RUN_TEST(test_write_16_bit_filters);
  RUN_TEST(test_filters_replace_a_missing_dimmer);
  RUN_TEST(test_filters_rest_behind_a_closed_shutter);
  RUN_TEST(test_sections_with_filters);
  RUN_TEST(test_beam_validation);
  RUN_TEST(test_beam_range);
  RUN_TEST(test_write_beam);
  RUN_TEST(test_dimmer_range);
  RUN_TEST(test_dimmer_range_needs_8_bits);
  RUN_TEST(test_write_dimmer_range);
  RUN_TEST(test_shared_dimmer_has_a_range);
  RUN_TEST(test_fixed_channel_validation);
  RUN_TEST(test_write_fixed_channels);
  RUN_TEST(test_section_validation);
  RUN_TEST(test_section_capabilities);
  RUN_TEST(test_sections_have_their_own_indexes);
  RUN_TEST(test_sections_count_towards_the_limit);
  RUN_TEST(test_write_sections_without_a_shared_dimmer);
  RUN_TEST(test_shared_dimmer_follows_the_brightest_section);
  RUN_TEST(test_shared_and_own_dimmer);
  RUN_TEST(test_shared_shutter_is_open_for_one_section);
  RUN_TEST(test_write_unknown_fixture);
  RUN_TEST(test_fixtures_keep_their_index);
  RUN_TEST(test_fixture_can_be_replaced);
  return UNITY_END();
}

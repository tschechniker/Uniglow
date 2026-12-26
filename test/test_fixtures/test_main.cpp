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

static const FixtureProfile kRgb =
    makeProfile(3, {{Capability::Red, 0}, {Capability::Green, 1}, {Capability::Blue, 2}});
static const FixtureProfile kDimmer = makeProfile(1, {{Capability::Dimmer, 0}});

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
  TEST_ASSERT_TRUE(kRgb.has(Capability::Blue));
  TEST_ASSERT_FALSE(kRgb.has(Capability::Dimmer));
}

static void test_profile_validation() {
  TEST_ASSERT_TRUE(kRgb.isValid());
  TEST_ASSERT_TRUE(makeProfile(2, {{Capability::Pan, 0, 1}}).isValid());
  TEST_ASSERT_TRUE(makeProfile(512, {{Capability::Dimmer, 511}}).isValid());

  TEST_ASSERT_FALSE(FixtureProfile{}.isValid());
  TEST_ASSERT_FALSE(makeProfile(3, {}).isValid());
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
  TEST_ASSERT_TRUE(patch.write(0, full, universe));
  TEST_ASSERT_TRUE(patch.write(1, full, universe));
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
  TEST_ASSERT_TRUE(patch.write(0, state, universe));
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
  patch.write(0, FixtureState().set(Capability::Pan, 0x12FF), universe);
  TEST_ASSERT_EQUAL_HEX8(0x12, universe.get(0));
}

static void test_write_scales_emitters_without_dimmer_channel() {
  Patch patch;
  patch.add(kRgb, at(1));
  Universe universe;
  FixtureState state = FixtureState().set(Capability::Red, kFullValue);
  patch.write(0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));  // dimmer is 0

  state.set(Capability::Dimmer, 0x8000);
  patch.write(0, state, universe);
  TEST_ASSERT_EQUAL_HEX8(0x80, universe.get(0));

  state.set(Capability::Dimmer, kFullValue);
  patch.write(0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(0));
}

static void test_write_keeps_emitters_with_dimmer_channel() {
  static const FixtureProfile rgbd = makeProfile(2, {{Capability::Dimmer, 0}, {Capability::Red, 1}});
  Patch patch;
  patch.add(rgbd, at(1));
  Universe universe;
  patch.write(0, FixtureState().set(Capability::Red, kFullValue), universe);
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
  patch.write(0, state, universe);
  TEST_ASSERT_EQUAL_UINT8(77, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(88, universe.get(1));
  TEST_ASSERT_EQUAL_UINT8(32, universe.get(2));
  patch.write(0, state.set(Capability::Shutter, 0), universe);
  TEST_ASSERT_EQUAL_UINT8(4, universe.get(2));
}

static void test_write_unknown_fixture() {
  const Patch patch;
  Universe universe;
  TEST_ASSERT_FALSE(patch.write(0, FixtureState(), universe));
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
  RUN_TEST(test_write_unknown_fixture);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include "uniglow/dmx.h"
#include "uniglow/dmx_frame.h"
#include "uniglow/dmx_timing.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static void test_address_converts_first_and_last_channel() {
  const auto first = DmxAddress::fromNumber(1);
  const auto last = DmxAddress::fromNumber(512);
  TEST_ASSERT_TRUE(first.has_value());
  TEST_ASSERT_TRUE(last.has_value());
  TEST_ASSERT_EQUAL_UINT16(0, first->index());
  TEST_ASSERT_EQUAL_UINT16(1, first->number());
  TEST_ASSERT_EQUAL_UINT16(511, last->index());
  TEST_ASSERT_EQUAL_UINT16(512, last->number());
}

static void test_address_rejects_numbers_outside_the_universe() {
  TEST_ASSERT_FALSE(DmxAddress::fromNumber(0).has_value());
  TEST_ASSERT_FALSE(DmxAddress::fromNumber(513).has_value());
  TEST_ASSERT_FALSE(DmxAddress::fromNumber(65537).has_value());  // 1 in 16 bits
}

static void test_universe_starts_dark() {
  const Universe universe;
  for (size_t i = 0; i < Universe::size(); ++i) TEST_ASSERT_EQUAL_UINT8(0, universe.get(i));
}

static void test_universe_stores_first_and_last_channel() {
  Universe universe;
  TEST_ASSERT_TRUE(universe.set(0, 11));
  TEST_ASSERT_TRUE(universe.set(511, 255));
  TEST_ASSERT_EQUAL_UINT8(11, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(511));
  TEST_ASSERT_EQUAL_UINT8(11, universe.data()[0]);
  TEST_ASSERT_EQUAL_UINT8(255, universe.data()[511]);
}

static void test_universe_ignores_indexes_outside() {
  Universe universe;
  TEST_ASSERT_FALSE(universe.set(512, 1));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(512));
}

static void test_universe_clear() {
  Universe universe;
  universe.set(0, 1);
  universe.set(511, 1);
  universe.clear();
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(511));
}

static void test_timing_fits_into_40_frames_per_second() {
  TEST_ASSERT_EQUAL_UINT32(4, DmxTiming::kBitUs);
  TEST_ASSERT_EQUAL_UINT32(200, DmxTiming::kBreakUs);
  TEST_ASSERT_EQUAL_UINT32(100, DmxTiming::kMarkUs);
  TEST_ASSERT_EQUAL_UINT32(22572, DmxTiming::kSlotsUs);
  TEST_ASSERT_EQUAL_UINT32(22872, DmxTiming::kFrameUs);
  TEST_ASSERT_EQUAL_UINT32(2128, DmxTiming::kReserveUs);
}

static void test_frame_has_start_code_and_all_channels() {
  Universe universe;
  universe.set(0, 11);
  universe.set(511, 255);
  DmxFrame frame;
  frame.set(universe);
  TEST_ASSERT_EQUAL_size_t(513, DmxFrame::size());
  TEST_ASSERT_EQUAL_UINT8(0, frame.data()[0]);
  TEST_ASSERT_EQUAL_UINT8(11, frame.data()[1]);
  TEST_ASSERT_EQUAL_UINT8(0, frame.data()[2]);
  TEST_ASSERT_EQUAL_UINT8(0, frame.data()[511]);
  TEST_ASSERT_EQUAL_UINT8(255, frame.data()[512]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_address_converts_first_and_last_channel);
  RUN_TEST(test_address_rejects_numbers_outside_the_universe);
  RUN_TEST(test_universe_starts_dark);
  RUN_TEST(test_universe_stores_first_and_last_channel);
  RUN_TEST(test_universe_ignores_indexes_outside);
  RUN_TEST(test_universe_clear);
  RUN_TEST(test_timing_fits_into_40_frames_per_second);
  RUN_TEST(test_frame_has_start_code_and_all_channels);
  return UNITY_END();
}

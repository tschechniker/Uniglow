// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <atomic>
#include <memory>
#include <thread>

#include "uniglow/dmx.h"
#include "uniglow/dmx_frame.h"
#include "uniglow/dmx_timing.h"
#include "uniglow/dmx_watchdog.h"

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

static void test_universe_knows_how_far_it_is_used() {
  Universe universe;
  TEST_ASSERT_EQUAL(0, universe.usedSize());
  universe.set(0, 0);  // the value does not matter
  TEST_ASSERT_EQUAL(1, universe.usedSize());
  universe.set(511, 0);
  universe.set(3, 1);
  universe.set(512, 1);
  TEST_ASSERT_EQUAL(512, universe.usedSize());
  universe.clear();
  TEST_ASSERT_EQUAL(0, universe.usedSize());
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

// A universe in which every channel has the same value.
static Universe filled(uint8_t value) {
  Universe universe;
  for (size_t i = 0; i < Universe::size(); ++i) universe.set(i, value);
  return universe;
}

static void test_buffer_sends_nothing_before_the_first_frame() {
  DmxFrameBuffer buffer;
  TEST_ASSERT_NULL(buffer.nextFrame());
  TEST_ASSERT_EQUAL_UINT32(0, buffer.repeated());
}

static void test_buffer_repeats_the_last_frame_if_the_next_one_is_late() {
  DmxFrameBuffer buffer;
  buffer.publish(filled(1));
  TEST_ASSERT_EQUAL_UINT8(1, buffer.nextFrame()[512]);
  TEST_ASSERT_EQUAL_UINT8(1, buffer.nextFrame()[512]);
  TEST_ASSERT_EQUAL_UINT8(1, buffer.nextFrame()[1]);
  TEST_ASSERT_EQUAL_UINT32(2, buffer.repeated());
  buffer.publish(filled(2));
  TEST_ASSERT_EQUAL_UINT8(2, buffer.nextFrame()[1]);
  TEST_ASSERT_EQUAL_UINT32(2, buffer.repeated());
}

static void test_buffer_never_changes_the_frame_that_is_sent() {
  DmxFrameBuffer buffer;
  buffer.publish(filled(1));
  const uint8_t* const sending = buffer.nextFrame();
  // More frames than there are places.
  for (uint8_t value = 2; value < 10; ++value) {
    buffer.publish(filled(value));
    TEST_ASSERT_EQUAL_UINT8(0, sending[0]);
    TEST_ASSERT_EACH_EQUAL_UINT8(1, sending + 1, 512);
  }
  // Older frames are skipped.
  const uint8_t* const next = buffer.nextFrame();
  TEST_ASSERT_EACH_EQUAL_UINT8(9, next + 1, 512);
  TEST_ASSERT_EQUAL_UINT32(0, buffer.repeated());
}

static void test_buffer_does_not_mix_frames_of_two_threads() {
  const auto buffer = std::make_unique<DmxFrameBuffer>();
  std::atomic<bool> stop{false};
  std::thread writer([&] {
    for (uint32_t i = 0; !stop; ++i) buffer->publish(filled(static_cast<uint8_t>(i)));
  });
  uint32_t checked = 0;
  uint32_t mixed = 0;
  while (checked < 100000) {
    const uint8_t* const frame = buffer->nextFrame();
    if (!frame) continue;
    ++checked;
    const uint8_t first = frame[1];
    for (size_t i = 2; i < DmxFrame::size(); ++i) {
      if (frame[i] != first) {
        ++mixed;
        break;
      }
    }
  }
  stop = true;
  writer.join();
  TEST_ASSERT_EQUAL_UINT32(0, mixed);
}

static void test_watchdog_notices_a_stopped_output() {
  DmxWatchdog watchdog;
  const uint32_t start = UINT32_MAX - 60;  // the time overflows during the test
  TEST_ASSERT_TRUE(watchdog.update(UINT32_MAX, start) == DmxState::Active);
  TEST_ASSERT_TRUE(watchdog.update(0, start + 25) == DmxState::Active);
  TEST_ASSERT_TRUE(watchdog.update(0, start + 124) == DmxState::Active);
  TEST_ASSERT_TRUE(watchdog.update(0, start + 125) == DmxState::Failed);
  TEST_ASSERT_TRUE(watchdog.update(0, start + 1000) == DmxState::Failed);
  TEST_ASSERT_TRUE(watchdog.update(1, start + 1025) == DmxState::Active);
}

static void test_watchdog_notices_an_output_that_never_starts() {
  DmxWatchdog watchdog;
  TEST_ASSERT_TRUE(watchdog.update(0, 5000) == DmxState::Active);
  TEST_ASSERT_TRUE(watchdog.update(0, 5099) == DmxState::Active);
  TEST_ASSERT_TRUE(watchdog.update(0, 5100) == DmxState::Failed);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_address_converts_first_and_last_channel);
  RUN_TEST(test_address_rejects_numbers_outside_the_universe);
  RUN_TEST(test_universe_starts_dark);
  RUN_TEST(test_universe_stores_first_and_last_channel);
  RUN_TEST(test_universe_ignores_indexes_outside);
  RUN_TEST(test_universe_clear);
  RUN_TEST(test_universe_knows_how_far_it_is_used);
  RUN_TEST(test_timing_fits_into_40_frames_per_second);
  RUN_TEST(test_frame_has_start_code_and_all_channels);
  RUN_TEST(test_buffer_sends_nothing_before_the_first_frame);
  RUN_TEST(test_buffer_repeats_the_last_frame_if_the_next_one_is_late);
  RUN_TEST(test_buffer_never_changes_the_frame_that_is_sent);
  RUN_TEST(test_buffer_does_not_mix_frames_of_two_threads);
  RUN_TEST(test_watchdog_notices_a_stopped_output);
  RUN_TEST(test_watchdog_notices_an_output_that_never_starts);
  return UNITY_END();
}

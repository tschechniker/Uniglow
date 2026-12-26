// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <limits>

#include "uniglow/effects.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr uint32_t kQuarter = 0x40000000U;
constexpr uint32_t kHalf = 0x80000000U;

// --- Phase ---

static void test_phase_advances_by_speed() {
  Phase phase;
  phase.advance(250, 1.0F);
  TEST_ASSERT_EQUAL_HEX32(kQuarter, phase.value());
  phase.advance(500, 0.5F);
  TEST_ASSERT_EQUAL_HEX32(kHalf, phase.value());
}

static void test_phase_wraps_and_runs_backwards() {
  Phase phase(0xC0000000U);
  phase.advance(500, 1.0F);
  TEST_ASSERT_EQUAL_HEX32(kQuarter, phase.value());
  phase.advance(500, -1.0F);
  TEST_ASSERT_EQUAL_HEX32(0xC0000000U, phase.value());
}

static void test_phase_ignores_whole_cycles_and_bad_speeds() {
  Phase phase(123);
  phase.advance(4000, 1.0F);
  TEST_ASSERT_EQUAL_UINT32(123, phase.value());
  phase.advance(0, 1.0F);
  phase.advance(1000, 0.0F);
  phase.advance(1000, std::numeric_limits<float>::quiet_NaN());
  phase.advance(1000, std::numeric_limits<float>::infinity());
  phase.advance(std::numeric_limits<uint32_t>::max(), std::numeric_limits<float>::max());
  TEST_ASSERT_EQUAL_UINT32(123, phase.value());
}

static void test_phase_speed_change_does_not_move_the_position() {
  Phase phase;
  phase.advance(100000, 0.123F);
  const uint32_t before = phase.value();
  phase.advance(0, 5.0F);
  TEST_ASSERT_EQUAL_UINT32(before, phase.value());
  phase.advance(1, 5.0F);  // 1 ms at 5 Hz is 0.5 % of a cycle
  TEST_ASSERT_UINT32_WITHIN(300, 21474836U, phase.value() - before);
}

static void test_phase_shifted_wraps() {
  TEST_ASSERT_EQUAL_HEX32(kQuarter, Phase(0xC0000000U).shifted(kHalf).value());
}

// --- ColorGradient ---

static ColorGradient redToBlue() {
  ColorGradient gradient;
  gradient.colors[0] = {65535, 0, 0};
  gradient.colors[1] = {0, 0, 65535};
  gradient.colorCount = 2;
  return gradient;
}

static void test_gradient_hits_colors_and_midpoints() {
  const ColorGradient gradient = redToBlue();
  Rgb color = gradient.sample(Phase(0));
  TEST_ASSERT_EQUAL_UINT16(65535, color.red);
  TEST_ASSERT_EQUAL_UINT16(0, color.blue);
  color = gradient.sample(Phase(kQuarter));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, color.red);
  TEST_ASSERT_UINT16_WITHIN(1, 32768, color.blue);
  color = gradient.sample(Phase(kHalf));
  TEST_ASSERT_EQUAL_UINT16(0, color.red);
  TEST_ASSERT_EQUAL_UINT16(65535, color.blue);
}

static void test_gradient_returns_to_the_first_color_without_a_jump() {
  const Rgb end = redToBlue().sample(Phase(0xFFFFFFFFU));
  TEST_ASSERT_UINT16_WITHIN(2, 65535, end.red);
  TEST_ASSERT_UINT16_WITHIN(2, 0, end.blue);
}

static void test_gradient_with_one_and_with_all_colors() {
  ColorGradient gradient;
  gradient.colors = {Rgb{1, 2, 3}, Rgb{10, 0, 0}, Rgb{20, 0, 0}, Rgb{30, 0, 0}};
  gradient.colorCount = 1;
  TEST_ASSERT_EQUAL_UINT16(3, gradient.sample(Phase(kHalf + 5)).blue);
  gradient.colorCount = 4;
  TEST_ASSERT_EQUAL_UINT16(10, gradient.sample(Phase(kQuarter)).red);
  TEST_ASSERT_EQUAL_UINT16(30, gradient.sample(Phase(0xC0000000U)).red);
}

static void test_gradient_validation() {
  ColorGradient gradient;
  TEST_ASSERT_FALSE(gradient.isValid());
  TEST_ASSERT_EQUAL_UINT16(0, gradient.sample(Phase(1)).red);
  gradient.colorCount = kMaxGradientColors + 1;
  TEST_ASSERT_FALSE(gradient.isValid());
  TEST_ASSERT_EQUAL_UINT16(0, gradient.sample(Phase(0xFFFFFFFFU)).red);
  gradient = redToBlue();
  TEST_ASSERT_TRUE(gradient.isValid());
  gradient.cyclesPerSecond = std::numeric_limits<float>::infinity();
  TEST_ASSERT_FALSE(gradient.isValid());
}

static void test_gradient_speed_respects_the_flash_limit() {
  ColorGradient gradient = redToBlue();
  TEST_ASSERT_EQUAL_FLOAT(1.0F, gradient.limitedSpeed(1.0F, 3.0F));
  TEST_ASSERT_EQUAL_FLOAT(3.0F, gradient.limitedSpeed(50.0F, 3.0F));
  TEST_ASSERT_EQUAL_FLOAT(-3.0F, gradient.limitedSpeed(-50.0F, 3.0F));
  gradient.colorCount = 4;  // on, off, on, off: two flashes per cycle
  TEST_ASSERT_EQUAL_FLOAT(1.5F, gradient.limitedSpeed(50.0F, 3.0F));
  gradient.colorCount = 1;
  TEST_ASSERT_EQUAL_FLOAT(50.0F, gradient.limitedSpeed(50.0F, 3.0F));
  TEST_ASSERT_EQUAL_FLOAT(0.0F, gradient.limitedSpeed(1.0F, 0.0F));
  TEST_ASSERT_EQUAL_FLOAT(0.0F, gradient.limitedSpeed(NAN, 3.0F));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_phase_advances_by_speed);
  RUN_TEST(test_phase_wraps_and_runs_backwards);
  RUN_TEST(test_phase_ignores_whole_cycles_and_bad_speeds);
  RUN_TEST(test_phase_speed_change_does_not_move_the_position);
  RUN_TEST(test_phase_shifted_wraps);
  RUN_TEST(test_gradient_hits_colors_and_midpoints);
  RUN_TEST(test_gradient_returns_to_the_first_color_without_a_jump);
  RUN_TEST(test_gradient_with_one_and_with_all_colors);
  RUN_TEST(test_gradient_validation);
  RUN_TEST(test_gradient_speed_respects_the_flash_limit);
  return UNITY_END();
}

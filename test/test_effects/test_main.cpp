// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <cstdlib>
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

// --- CircleMovement ---

static void test_circle_quarter_points() {
  CircleMovement circle;
  circle.panRadius = 10000;
  circle.tiltRadius = 5000;
  const PanTilt right = circle.sample(Phase(0));
  const PanTilt top = circle.sample(Phase(kQuarter));
  const PanTilt left = circle.sample(Phase(kHalf));
  TEST_ASSERT_UINT16_WITHIN(1, 42768, right.pan);
  TEST_ASSERT_UINT16_WITHIN(1, 32768, right.tilt);
  TEST_ASSERT_UINT16_WITHIN(1, 32768, top.pan);
  TEST_ASSERT_UINT16_WITHIN(1, 37768, top.tilt);
  TEST_ASSERT_UINT16_WITHIN(1, 22768, left.pan);
}

static void test_circle_stays_inside_the_16_bit_range() {
  CircleMovement circle;
  circle.center = {65535, 0};
  circle.panRadius = 65535;
  circle.tiltRadius = 65535;
  const PanTilt right = circle.sample(Phase(0));
  const PanTilt bottom = circle.sample(Phase(0xC0000000U));
  TEST_ASSERT_EQUAL_UINT16(65535, right.pan);
  TEST_ASSERT_EQUAL_UINT16(0, bottom.tilt);
}

static void test_circle_validation() {
  CircleMovement circle;
  TEST_ASSERT_TRUE(circle.isValid());
  circle.cyclesPerSecond = NAN;
  TEST_ASSERT_FALSE(circle.isValid());
}

// Speed changes at any time must not make light or movement jump.
static void test_changing_speed_every_frame_never_jumps() {
  CircleMovement circle;
  circle.panRadius = 20000;
  circle.tiltRadius = 20000;
  const ColorGradient gradient = redToBlue();
  const float speeds[] = {0.05F, 1.0F, 0.0F, 0.7F, -1.0F, 0.3F};
  constexpr float kMaxSpeed = 1.0F;
  constexpr uint32_t kFrameMs = 25;
  // Highest possible change per frame: circumference and two full fades.
  const int maxMove = static_cast<int>(6.2832F * 20000.0F * kMaxSpeed * 0.025F) + 2;
  const int maxFade = static_cast<int>(2.0F * 65535.0F * kMaxSpeed * 0.025F) + 2;

  Phase phase;
  PanTilt position = circle.sample(phase);
  Rgb color = gradient.sample(phase);
  for (int frame = 0; frame < 4000; ++frame) {
    phase.advance(kFrameMs, speeds[frame % 6]);
    const PanTilt nextPosition = circle.sample(phase);
    const Rgb nextColor = gradient.sample(phase);
    TEST_ASSERT_LESS_OR_EQUAL_INT(maxMove, std::abs(nextPosition.pan - position.pan));
    TEST_ASSERT_LESS_OR_EQUAL_INT(maxMove, std::abs(nextPosition.tilt - position.tilt));
    TEST_ASSERT_LESS_OR_EQUAL_INT(maxFade, std::abs(nextColor.red - color.red));
    TEST_ASSERT_LESS_OR_EQUAL_INT(maxFade, std::abs(nextColor.blue - color.blue));
    position = nextPosition;
    color = nextColor;
  }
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
  RUN_TEST(test_circle_quarter_points);
  RUN_TEST(test_circle_stays_inside_the_16_bit_range);
  RUN_TEST(test_circle_validation);
  RUN_TEST(test_changing_speed_every_frame_never_jumps);
  return UNITY_END();
}

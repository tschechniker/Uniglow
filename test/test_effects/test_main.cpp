// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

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

// --- Movement ---

static void test_circle_quarter_points() {
  Movement circle;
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
  Movement circle;
  circle.center = {65535, 0};
  circle.panRadius = 65535;
  circle.tiltRadius = 65535;
  const PanTilt right = circle.sample(Phase(0));
  const PanTilt bottom = circle.sample(Phase(0xC0000000U));
  TEST_ASSERT_EQUAL_UINT16(65535, right.pan);
  TEST_ASSERT_EQUAL_UINT16(0, bottom.tilt);
  circle.shape = MovementShape::Rectangle;
  const PanTilt corner = circle.sample(Phase(0));
  TEST_ASSERT_EQUAL_UINT16(65535, corner.pan);
  TEST_ASSERT_EQUAL_UINT16(65535, corner.tilt);
}

static void test_circle_validation() {
  Movement circle;
  TEST_ASSERT_TRUE(circle.isValid());
  circle.cyclesPerSecond = NAN;
  TEST_ASSERT_FALSE(circle.isValid());
}

static Movement shaped(MovementShape shape) {
  Movement movement;
  movement.shape = shape;
  movement.panRadius = 20000;
  movement.tiltRadius = 10000;
  movement.seed = 7;
  if (shape == MovementShape::Points) {
    movement.pointCount = 3;
    movement.points = {PanTilt{0, 65535}, PanTilt{65535, 0}, PanTilt{30000, 40000}};
  }
  return movement;
}

static void expectAt(const Movement& movement, uint32_t phase, int pan, int tilt) {
  const PanTilt position = movement.sample(Phase(phase));
  TEST_ASSERT_INT_WITHIN(3, pan, position.pan);
  TEST_ASSERT_INT_WITHIN(3, tilt, position.tilt);
}

static void test_line_swings_back_and_forth() {
  Movement line = shaped(MovementShape::Line);
  expectAt(line, 0, 52768, 32768);
  expectAt(line, kQuarter, 32768, 32768);
  expectAt(line, kHalf, 12768, 32768);
  line.rotation = kQuarter;  // upright, still with the pan radius
  expectAt(line, 0, 32768, 52768);
  line.rotation = kQuarter / 2;
  expectAt(line, 0, 32768 + 14142, 32768 + 14142);
}

static void test_eight_crosses_the_center() {
  Movement eight = shaped(MovementShape::Eight);
  expectAt(eight, 0, 32768, 32768);
  expectAt(eight, kQuarter / 2, 32768 + 14142, 42768);
  expectAt(eight, kQuarter, 52768, 32768);
  expectAt(eight, kHalf, 32768, 32768);
  expectAt(eight, kHalf + kQuarter / 2, 32768 - 14142, 42768);
  eight.rotation = kQuarter;
  expectAt(eight, kQuarter, 32768, 52768);
}

static void test_rectangle_reaches_its_corners() {
  const Movement rectangle = shaped(MovementShape::Rectangle);
  expectAt(rectangle, 0, 52768, 42768);
  expectAt(rectangle, kQuarter / 2, 32768, 42768);
  expectAt(rectangle, kQuarter, 12768, 42768);
  expectAt(rectangle, kHalf, 12768, 22768);
  expectAt(rectangle, kHalf + kQuarter, 52768, 22768);
}

static void test_star_has_five_tips_at_the_same_distance() {
  Movement star = shaped(MovementShape::Star);
  star.tiltRadius = star.panRadius;
  expectAt(star, 0, 32768, 52768);
  for (uint32_t tip = 0; tip < 5; ++tip) {
    const PanTilt position = star.sample(Phase(858993459U * tip + (tip > 0 ? 1U : 0U)));
    TEST_ASSERT_FLOAT_WITHIN(5.0F, 20000.0F,
                             std::hypot(static_cast<float>(position.pan) - 32768.0F,
                                        static_cast<float>(position.tilt) - 32768.0F));
  }
}

static void test_random_depends_only_on_the_seed() {
  const Movement random = shaped(MovementShape::Random);
  Movement other = random;
  other.seed = 8;
  int differences = 0;
  int minPan = 65535;
  int maxPan = 0;
  for (uint32_t i = 0; i < 160; ++i) {
    const Phase phase(i * 26843545U);
    const PanTilt a = random.sample(phase);
    const PanTilt b = Movement(random).sample(phase);
    TEST_ASSERT_EQUAL_UINT16(a.pan, b.pan);
    TEST_ASSERT_EQUAL_UINT16(a.tilt, b.tilt);
    TEST_ASSERT_INT_WITHIN(20001, 32768, a.pan);
    TEST_ASSERT_INT_WITHIN(10001, 32768, a.tilt);
    minPan = std::min<int>(minPan, a.pan);
    maxPan = std::max<int>(maxPan, a.pan);
    if (std::abs(a.pan - other.sample(phase).pan) > 500) ++differences;
  }
  TEST_ASSERT_GREATER_THAN_INT(80, differences);
  TEST_ASSERT_GREATER_THAN_INT(20000, maxPan - minPan);  // uses the size
}

static void test_points_are_reached_and_held() {
  Movement movement = shaped(MovementShape::Points);
  movement.pointCount = 2;
  expectAt(movement, 0, 0, 65535);
  expectAt(movement, kQuarter, 32768, 32768);
  expectAt(movement, kHalf, 65535, 0);
  movement.hold = 32768;  // half of each step
  expectAt(movement, kQuarter - 1000, 0, 65535);
  expectAt(movement, kQuarter + kQuarter / 2, 32768, 32768);
  expectAt(movement, kHalf - 1000, 65535, 0);
  // Backwards, the phase falls: rest at the point above, then go down.
  movement.cyclesPerSecond = -0.1F;
  expectAt(movement, kHalf - 1000, 65535, 0);
  expectAt(movement, kQuarter + 1000, 65535, 0);
  expectAt(movement, kQuarter / 2, 32768, 32768);
  expectAt(movement, 0, 0, 65535);
}

static void test_points_use_all_entries_and_the_whole_range() {
  Movement movement = shaped(MovementShape::Points);
  movement.pointCount = kMaxMovementPoints;
  movement.points.fill({0, 0});
  movement.points.back() = {65535, 65535};
  expectAt(movement, 7U << 29, 65535, 65535);
  movement.hold = Movement::kMaxHold;
  expectAt(movement, 0xFFFFFFFFU, 0, 0);
  expectAt(movement, 7U << 29, 65535, 65535);
}

static void test_movement_validation() {
  for (size_t i = 0; i < kMovementShapeCount; ++i) {
    TEST_ASSERT_TRUE(shaped(static_cast<MovementShape>(i)).isValid());
  }
  Movement movement = shaped(MovementShape::Points);
  movement.pointCount = 1;
  TEST_ASSERT_FALSE(movement.isValid());
  movement.pointCount = kMaxMovementPoints + 1;
  TEST_ASSERT_FALSE(movement.isValid());
  expectAt(movement, kHalf, 32768, 32768);  // does not read beyond the end
  movement = shaped(MovementShape::Circle);
  movement.hold = Movement::kMaxHold + 1;
  TEST_ASSERT_FALSE(movement.isValid());
  movement = Movement();
  movement.shape = static_cast<MovementShape>(kMovementShapeCount);
  TEST_ASSERT_FALSE(movement.isValid());
}

// Also across the end of the cycle, where the phase overflows.
static void test_no_shape_jumps() {
  constexpr uint32_t kSteps = 4096;
  for (size_t i = 0; i < kMovementShapeCount; ++i) {
    Movement movement = shaped(static_cast<MovementShape>(i));
    movement.rotation = 123456789U;
    PanTilt last = movement.sample(Phase(0xFFFFFFFFU));
    for (uint32_t step = 0; step <= kSteps; ++step) {
      const PanTilt next = movement.sample(Phase(step * (0xFFFFFFFFU / kSteps)));
      TEST_ASSERT_INT_WITHIN(250, last.pan, next.pan);
      TEST_ASSERT_INT_WITHIN(250, last.tilt, next.tilt);
      last = next;
    }
  }
}

// Speed changes at any time must not make light or movement jump.
static void test_changing_speed_every_frame_never_jumps() {
  Movement circle;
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

// --- Brightness ---

static DimmerEffect dimmerOf(DimmerShape shape) {
  DimmerEffect effect;
  effect.shape = shape;
  return effect;
}

static void test_waves_reach_their_levels() {
  struct Expected {
    DimmerShape shape;
    uint16_t start, quarter, half, end;
  };
  for (const Expected& expected : {Expected{DimmerShape::Sine, 65535, 32768, 0, 65535},
                                   Expected{DimmerShape::Triangle, 65535, 32768, 0, 65535},
                                   Expected{DimmerShape::RampUp, 0, 16384, 32768, 65535},
                                   Expected{DimmerShape::RampDown, 65535, 49151, 32768, 0},
                                   Expected{DimmerShape::Pulse, 65535, 65535, 0, 0}}) {
    const DimmerEffect effect = dimmerOf(expected.shape);
    TEST_ASSERT_UINT16_WITHIN(1, expected.start, effect.sample(Phase(0)));
    TEST_ASSERT_UINT16_WITHIN(1, expected.quarter, effect.sample(Phase(kQuarter)));
    TEST_ASSERT_UINT16_WITHIN(1, expected.half, effect.sample(Phase(kHalf)));
    TEST_ASSERT_UINT16_WITHIN(1, expected.end, effect.sample(Phase(0xFFFFFFFFU)));
  }
}

static void test_waves_stay_between_their_levels() {
  for (size_t shape = 0; shape < kDimmerShapeCount; ++shape) {
    if (static_cast<DimmerShape>(shape) == DimmerShape::Chase) continue;
    DimmerEffect effect = dimmerOf(static_cast<DimmerShape>(shape));
    effect.low = 1000;
    effect.high = 50000;
    effect.fade = 65535;
    uint16_t lowest = 65535;
    uint16_t highest = 0;
    for (uint32_t i = 0; i < 4096; ++i) {
      const uint16_t value = effect.sample(Phase(i << 20));
      lowest = std::min(lowest, value);
      highest = std::max(highest, value);
    }
    TEST_ASSERT_UINT16_WITHIN(20, 1000, lowest);
    TEST_ASSERT_UINT16_WITHIN(20, 50000, highest);
    TEST_ASSERT_TRUE(lowest >= 1000 && highest <= 50000);
  }
}

static void test_pulse_edges() {
  DimmerEffect effect = dimmerOf(DimmerShape::Pulse);
  effect.hold = 16384;  // a quarter
  TEST_ASSERT_EQUAL_UINT16(65535, effect.sample(Phase(kQuarter - 1024)));
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(kQuarter)));
  effect.fade = 65535;  // both edges take a quarter
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(0)));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, effect.sample(Phase(kQuarter / 2)));
  TEST_ASSERT_EQUAL_UINT16(65535, effect.sample(Phase(kQuarter)));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, effect.sample(Phase(kQuarter + kQuarter / 2)));
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(kHalf)));
  effect.hold = 0;
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(0)));
}

static void test_dimmer_validation() {
  DimmerEffect effect;
  TEST_ASSERT_TRUE(effect.isValid());
  effect.hold = DimmerEffect::kMaxHold + 1;
  TEST_ASSERT_FALSE(effect.isValid());
  effect = DimmerEffect();
  effect.cyclesPerSecond = NAN;
  TEST_ASSERT_FALSE(effect.isValid());
  TEST_ASSERT_FALSE(dimmerOf(static_cast<DimmerShape>(kDimmerShapeCount)).isValid());
}

static void test_wave_speed_respects_the_flash_limit() {
  const DimmerEffect effect;
  TEST_ASSERT_EQUAL_FLOAT(3.0F, effect.maxSpeed(3.0F));
  TEST_ASSERT_EQUAL_FLOAT(0.0F, effect.maxSpeed(-1.0F));
  TEST_ASSERT_EQUAL_FLOAT(0.0F, effect.maxSpeed(NAN));
}

static DimmerEffect chaseOf(ChasePattern pattern, uint8_t width = 1) {
  DimmerEffect effect = dimmerOf(DimmerShape::Chase);
  effect.pattern = pattern;
  effect.width = width;
  return effect;
}

// The middle of a step.
static Phase stepPhase(uint32_t step, uint32_t steps) {
  return Phase(static_cast<uint32_t>(((uint64_t{step} * 2 + 1) << 31) / steps));
}

// All steps of a chase, for example "X-- -X- --X".
static std::string chart(const DimmerEffect& effect, uint32_t count) {
  std::string text;
  const uint32_t steps = effect.steps(count);
  for (uint32_t step = 0; step < steps; ++step) {
    if (step > 0) text += ' ';
    for (uint32_t i = 0; i < count; ++i) {
      text += effect.sample(stepPhase(step, steps), i, count) == 65535 ? 'X' : '-';
    }
  }
  return text;
}

static void test_chase_patterns() {
  struct Expected {
    ChasePattern pattern;
    uint8_t width;
    uint32_t count;
    const char* steps;
  };
  const Expected all[] = {
      {ChasePattern::Forward, 1, 1, "X"},
      {ChasePattern::Forward, 1, 3, "X-- -X- --X"},
      {ChasePattern::Forward, 2, 4, "X--X XX-- -XX- --XX"},
      {ChasePattern::Forward, 9, 2, "XX XX"},
      {ChasePattern::Bounce, 1, 1, "X"},
      {ChasePattern::Bounce, 1, 2, "X- -X"},
      {ChasePattern::Bounce, 1, 3, "X-- -X- --X -X-"},
      {ChasePattern::Bounce, 2, 4, "XX-- -XX- --XX -XX-"},
      {ChasePattern::Bounce, 9, 3, "XXX"},
      {ChasePattern::Center, 1, 1, "X"},
      {ChasePattern::Center, 1, 2, "XX"},
      {ChasePattern::Center, 1, 5, "--X-- -X-X- X---X"},
      {ChasePattern::Center, 1, 6, "--XX-- -X--X- X----X"},
      {ChasePattern::Alternate, 1, 1, "X -"},
      {ChasePattern::Alternate, 1, 4, "X-X- -X-X"},
      {ChasePattern::Alternate, 2, 5, "XX--X --XX-"},
      {ChasePattern::Fill, 1, 1, "- X"},
      {ChasePattern::Fill, 1, 3, "--- X-- XX- XXX"},
      {ChasePattern::Fill, 2, 3, "--- XX- XXX"},
  };
  for (const Expected& expected : all) {
    TEST_ASSERT_EQUAL_STRING(
        expected.steps, chart(chaseOf(expected.pattern, expected.width), expected.count).c_str());
  }
}

static void test_chase_fades_between_steps() {
  DimmerEffect effect = chaseOf(ChasePattern::Forward);
  effect.fade = 65535;
  // The first step of four begins with the last fixture and ends with the first.
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(0), 0, 4));
  TEST_ASSERT_EQUAL_UINT16(65535, effect.sample(Phase(0), 3, 4));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, effect.sample(Phase(kQuarter / 2), 0, 4));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, effect.sample(Phase(kQuarter / 2), 3, 4));
  TEST_ASSERT_EQUAL_UINT16(65535, effect.sample(Phase(kQuarter), 0, 4));
}

// Between two frames, a soft chase only moves as far as the phase does.
static void test_soft_chases_never_jump() {
  constexpr uint32_t kFrames = 65536;
  for (size_t pattern = 0; pattern < kChasePatternCount; ++pattern) {
    for (const uint32_t count : {1U, 2U, 3U, 64U}) {
      for (const uint8_t width : {uint8_t{1}, uint8_t{3}, uint8_t{255}}) {
        DimmerEffect effect = chaseOf(static_cast<ChasePattern>(pattern), width);
        effect.fade = 65535;
        const int most = static_cast<int>(65536 * effect.steps(count) / kFrames) + 2;
        for (const uint32_t position : {0U, count / 2, count - 1}) {
          int last = effect.sample(Phase(0U - 65536U), position, count);
          for (uint32_t frame = 0; frame < kFrames; ++frame) {
            const int value = effect.sample(Phase(frame << 16), position, count);
            TEST_ASSERT_LESS_OR_EQUAL_INT(most, std::abs(value - last));
            last = value;
          }
        }
      }
    }
  }
}

static void test_chase_ignores_unknown_places() {
  const DimmerEffect effect = chaseOf(ChasePattern::Center);
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(0), 0, 0));
  TEST_ASSERT_EQUAL_UINT16(0, effect.sample(Phase(0), 5, 5));
  TEST_ASSERT_EQUAL_FLOAT(6.0F, effect.maxSpeed(3.0F));
  TEST_ASSERT_FALSE(chaseOf(ChasePattern::Forward, 0).isValid());
  TEST_ASSERT_FALSE(chaseOf(static_cast<ChasePattern>(kChasePatternCount)).isValid());
}

static void test_spread_puts_later_fixtures_behind() {
  const uint32_t row[] = {0, 3 * kQuarter, 2 * kQuarter, kQuarter};
  const uint32_t center[] = {2 * kQuarter, 0, 0, 2 * kQuarter};
  for (uint32_t i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL_HEX32(0, spreadOffset(Spread::Same, i, 4));
    TEST_ASSERT_EQUAL_HEX32(row[i], spreadOffset(Spread::Row, i, 4));
    TEST_ASSERT_EQUAL_HEX32(center[i], spreadOffset(Spread::Center, i, 4));
    TEST_ASSERT_EQUAL_HEX32(i % 2 * 0x80000000U, spreadOffset(Spread::Alternate, i, 4));
    for (uint32_t k = 0; k < i; ++k) {
      const uint32_t distance =
          spreadOffset(Spread::Random, i, 4) - spreadOffset(Spread::Random, k, 4);
      TEST_ASSERT_TRUE(distance > kQuarter / 4 && distance < 0U - kQuarter / 4);
    }
  }
  TEST_ASSERT_EQUAL_HEX32(0, spreadOffset(Spread::Center, 1, 3));  // the one in the middle
  for (size_t i = 0; i < kSpreadCount; ++i) {
    const auto spread = static_cast<Spread>(i);
    TEST_ASSERT_EQUAL_HEX32(0, spreadOffset(spread, 0, 0));
    TEST_ASSERT_EQUAL_HEX32(0, spreadOffset(spread, 5, 4));  // out of range
    if (spread != Spread::Random) TEST_ASSERT_EQUAL_HEX32(0, spreadOffset(spread, 0, 1));
    ColorGradient gradient;
    gradient.colorCount = 1;
    gradient.spread = spread;
    TEST_ASSERT_TRUE(gradient.isValid());
  }
  const auto unknown = static_cast<Spread>(kSpreadCount);
  ColorGradient gradient;
  gradient.colorCount = 1;
  gradient.spread = unknown;
  TEST_ASSERT_FALSE(gradient.isValid());
  Movement movement;
  movement.spread = unknown;
  TEST_ASSERT_FALSE(movement.isValid());
  DimmerEffect dimmer;
  dimmer.spread = unknown;
  TEST_ASSERT_FALSE(dimmer.isValid());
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
  RUN_TEST(test_line_swings_back_and_forth);
  RUN_TEST(test_eight_crosses_the_center);
  RUN_TEST(test_rectangle_reaches_its_corners);
  RUN_TEST(test_star_has_five_tips_at_the_same_distance);
  RUN_TEST(test_random_depends_only_on_the_seed);
  RUN_TEST(test_points_are_reached_and_held);
  RUN_TEST(test_points_use_all_entries_and_the_whole_range);
  RUN_TEST(test_movement_validation);
  RUN_TEST(test_no_shape_jumps);
  RUN_TEST(test_changing_speed_every_frame_never_jumps);
  RUN_TEST(test_waves_reach_their_levels);
  RUN_TEST(test_waves_stay_between_their_levels);
  RUN_TEST(test_pulse_edges);
  RUN_TEST(test_dimmer_validation);
  RUN_TEST(test_wave_speed_respects_the_flash_limit);
  RUN_TEST(test_chase_patterns);
  RUN_TEST(test_chase_fades_between_steps);
  RUN_TEST(test_soft_chases_never_jump);
  RUN_TEST(test_chase_ignores_unknown_places);
  RUN_TEST(test_spread_puts_later_fixtures_behind);
  return UNITY_END();
}

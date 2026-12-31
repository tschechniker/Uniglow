// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <array>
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

constexpr MotionRange kRange{540, 270};

static float panOf(const PanTilt& position, const MotionRange& range = kRange) {
  return (static_cast<float>(position.pan) / 65535.0F - 0.5F) * static_cast<float>(range.pan);
}

static float tiltOf(const PanTilt& position, const MotionRange& range = kRange) {
  return (static_cast<float>(position.tilt) / 65535.0F - 0.5F) * static_cast<float>(range.tilt);
}

using Vector = std::array<float, 3>;

// Where a light with this pan and tilt really points.
static Vector beamOf(float panDegrees, float tiltDegrees) {
  constexpr float kRadians = 3.14159265F / 180.0F;
  const float pan = panDegrees * kRadians;
  const float tilt = tiltDegrees * kRadians;
  return {std::sin(tilt) * std::cos(pan), std::sin(tilt) * std::sin(pan), std::cos(tilt)};
}

static Vector beamOf(const PanTilt& position, const MotionRange& range = kRange) {
  return beamOf(panOf(position, range), tiltOf(position, range));
}

static float degreesBetween(const Vector& a, const Vector& b) {
  float square = 0.0F;
  for (size_t i = 0; i < 3; ++i) square += (a[i] - b[i]) * (a[i] - b[i]);
  return 2.0F * std::asin(std::min(std::sqrt(square) / 2.0F, 1.0F)) * 180.0F / 3.14159265F;
}

static Movement shaped(MovementShape shape) {
  Movement movement;
  movement.shape = shape;
  movement.center = {30.0F, 90.0F};
  movement.width = 20.0F;
  movement.height = 10.0F;
  movement.seed = 7;
  if (shape == MovementShape::Points) {
    movement.pointCount = 3;
    movement.points = {PanTilt{0, 65535}, PanTilt{65535, 0}, PanTilt{30000, 40000}};
  }
  return movement;
}

static void test_circle_is_round_with_every_head() {
  constexpr MotionRange kRanges[] = {{540, 270}, {540, 180}, {360, 180}, {630, 240}};
  for (const float tilt : {30.0F, 45.0F, 70.0F}) {
    Movement circle;
    circle.center = {20.0F, tilt};
    const Vector center = beamOf(20.0F, tilt);
    for (uint32_t i = 0; i < 64; ++i) {
      const Phase phase(i << 26);
      const Vector first = beamOf(circle.sample(phase, kRange));
      for (const MotionRange& range : kRanges) {
        const Vector beam = beamOf(circle.sample(phase, range), range);
        TEST_ASSERT_FLOAT_WITHIN(0.05F, 15.0F, degreesBetween(center, beam));
        TEST_ASSERT_FLOAT_WITHIN(0.05F, 0.0F, degreesBetween(first, beam));
      }
    }
  }
}

static void test_circle_quarter_points() {
  Movement circle;
  circle.center = {0.0F, 45.0F};
  const PanTilt outer = circle.sample(Phase(kQuarter), kRange);
  const PanTilt inner = circle.sample(Phase(kHalf + kQuarter), kRange);
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 0.0F, panOf(outer));
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 60.0F, tiltOf(outer));
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 0.0F, panOf(inner));
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 30.0F, tiltOf(inner));
  const PanTilt right = circle.sample(Phase(0), kRange);
  const PanTilt left = circle.sample(Phase(kHalf), kRange);
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 20.75F, panOf(right));  // atan(tan 15° / sin 45°)
  TEST_ASSERT_FLOAT_WITHIN(0.02F, -20.75F, panOf(left));
}

// 180 degrees of tilt end at 90, although this circle goes on to 110.
static void test_movement_stays_inside_the_range_of_the_head() {
  Movement circle;
  circle.center = {180.0F, 90.0F};
  circle.width = circle.height = 20.0F;
  constexpr MotionRange kSmall{360, 180};
  const PanTilt outer = circle.sample(Phase(kQuarter), kSmall);
  TEST_ASSERT_EQUAL_UINT16(65535, outer.tilt);
  const PanTilt right = circle.sample(Phase(0), kSmall);
  TEST_ASSERT_EQUAL_UINT16(65535, right.pan);
  const PanTilt left = circle.sample(Phase(kHalf), kSmall);
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 160.0F, panOf(left, kSmall));
}

static void test_circle_validation() {
  const Movement good;
  TEST_ASSERT_TRUE(good.isValid());
  const auto rejects = [&](float value, auto member) {
    Movement movement = good;
    member(movement) = value;
    TEST_ASSERT_FALSE(movement.isValid());
  };
  rejects(NAN, [](Movement& m) -> float& { return m.cyclesPerSecond; });
  for (const float value : {NAN, INFINITY, -180.1F, 180.1F}) {
    rejects(value, [](Movement& m) -> float& { return m.center.pan; });
  }
  for (const float value : {NAN, -0.1F, 135.1F}) {
    rejects(value, [](Movement& m) -> float& { return m.center.tilt; });
  }
  for (const float value : {NAN, -0.1F, 60.1F}) {
    rejects(value, [](Movement& m) -> float& { return m.width; });
    rejects(value, [](Movement& m) -> float& { return m.height; });
  }
}

// No matter where the center is, how large the shape is or how it is turned:
// pan never has to turn faster than a head may follow, and stays in its range.
static void test_no_shape_needs_a_jump_near_the_pan_axis() {
  constexpr uint32_t kSteps = 2048;
  for (size_t i = 0; i < kMovementShapeCount; ++i) {
    Movement movement = shaped(static_cast<MovementShape>(i));
    if (movement.shape == MovementShape::Points) continue;
    for (const float tilt : {0.0F, 3.0F, 9.9F, 10.0F, 20.0F, 45.0F, 90.0F, 135.0F}) {
      for (const float width : {0.0F, 1.0F, 5.0F, 25.0F, 60.0F}) {
        for (const float height : {0.0F, 1.0F, 5.0F, 25.0F, 60.0F}) {
          for (const uint32_t rotation : {0U, 0x15555555U, kQuarter, 0xE0000000U}) {
            movement.center = {movement.rotation == 0 ? 0.0F : 40.0F, tilt};
            movement.width = width;
            movement.height = height;
            movement.rotation = rotation;
            constexpr MotionRange kWide{1080, 360};
            PanTilt last = movement.sample(Phase(0U - (0xFFFFFFFFU / kSteps)), kWide);
            for (uint32_t step = 0; step <= kSteps; ++step) {
              const PanTilt next = movement.sample(Phase(step * (0xFFFFFFFFU / kSteps)), kWide);
              // The fastest one takes 5.8 degrees per step, a jump up to 180.
              TEST_ASSERT_FLOAT_WITHIN(6.0F, panOf(last, kWide), panOf(next, kWide));
              TEST_ASSERT_FLOAT_WITHIN(2.5F, tiltOf(last, kWide), tiltOf(next, kWide));
              TEST_ASSERT_FLOAT_WITHIN(270.0F, 0.0F, panOf(next, kWide));
              last = next;
            }
          }
        }
      }
    }
  }
}

// One round forwards and one back, because pan cannot turn on forever.
static void test_circle_around_the_pan_axis() {
  Movement circle;
  TEST_ASSERT_EQUAL_FLOAT(0.0F, circle.center.tilt);
  TEST_ASSERT_EQUAL_UINT32(2, circle.roundsPerCycle());
  TEST_ASSERT_EQUAL_UINT32(2, circle.beatSteps());
  for (const float pan : {0.0F, 100.0F, -180.0F}) {
    circle.center.pan = pan;
    float last = 1000.0F;
    for (uint32_t i = 0; i <= 64; ++i) {
      const PanTilt there = circle.sample(Phase(i << 25), kRange);
      const PanTilt back = circle.sample(Phase(0U - (i << 25)), kRange);
      TEST_ASSERT_FLOAT_WITHIN(0.02F, 15.0F, tiltOf(there));
      TEST_ASSERT_UINT16_WITHIN(2, there.pan, back.pan);
      TEST_ASSERT_TRUE(panOf(there) < last);  // never stops on the way
      last = panOf(there);
    }
    TEST_ASSERT_FLOAT_WITHIN(0.05F, 180.0F, panOf(circle.sample(Phase(0), kRange)));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, 0.0F, panOf(circle.sample(Phase(kQuarter), kRange)));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, -180.0F, panOf(circle.sample(Phase(kHalf), kRange)));
  }
  circle.center.tilt = 45.0F;
  TEST_ASSERT_EQUAL_UINT32(1, circle.roundsPerCycle());
}

// The axis is inside the shape, but not in its center.
static void test_circle_with_the_pan_axis_inside_is_still_round() {
  Movement circle;
  circle.center = {30.0F, 20.0F};
  circle.width = circle.height = 40.0F;
  TEST_ASSERT_EQUAL_UINT32(2, circle.roundsPerCycle());
  const Vector center = beamOf(30.0F, 20.0F);
  for (uint32_t i = 0; i < 64; ++i) {
    const Vector beam = beamOf(circle.sample(Phase(i << 26), kRange));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, 40.0F, degreesBetween(center, beam));
  }
}

// Pan rests and tilt goes on to the other side.
static void test_line_goes_through_the_pan_axis() {
  Movement line;
  line.shape = MovementShape::Line;
  line.width = 30.0F;
  for (const uint32_t rotation : {0U, kQuarter, kHalf, 0xC0000000U}) {
    line.rotation = rotation;
    const float pan = panOf(line.sample(Phase(0), kRange));
    const Vector start = beamOf(line.sample(Phase(0), kRange));
    const Vector end = beamOf(line.sample(Phase(kHalf), kRange));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, 60.0F, degreesBetween(start, end));
    TEST_ASSERT_FLOAT_WITHIN(0.02F, 0.0F, tiltOf(line.sample(Phase(kQuarter), kRange)));
    for (uint32_t i = 0; i < 64; ++i) {
      TEST_ASSERT_FLOAT_WITHIN(0.02F, pan, panOf(line.sample(Phase(i << 26), kRange)));
    }
  }
  // Without rotation, it starts where pan turns to 90 degrees.
  line.rotation = 0;
  TEST_ASSERT_FLOAT_WITHIN(0.05F, 0.0F, degreesBetween(beamOf(90.0F, 30.0F),
                                                      beamOf(line.sample(Phase(0), kRange))));
}

// The shapes seen along the pan axis, with pan 0 at the top.
static void test_shapes_around_the_pan_axis_keep_their_form() {
  const auto expectSeen = [](const Movement& movement, uint32_t phase, float x, float y) {
    const PanTilt position = movement.sample(Phase(phase), kRange);
    const float pan = panOf(position) * 3.14159265F / 180.0F;
    TEST_ASSERT_FLOAT_WITHIN(0.1F, x, tiltOf(position) * std::sin(pan));
    TEST_ASSERT_FLOAT_WITHIN(0.1F, y, tiltOf(position) * std::cos(pan));
  };
  Movement eight;
  eight.shape = MovementShape::Eight;
  eight.width = 20.0F;
  eight.height = 10.0F;
  expectSeen(eight, 0, 0.0F, 0.0F);
  expectSeen(eight, kQuarter / 2, 14.142F, 10.0F);
  expectSeen(eight, kQuarter, 20.0F, 0.0F);
  expectSeen(eight, kQuarter + kQuarter / 2, 14.142F, -10.0F);
  expectSeen(eight, kHalf + kQuarter / 2, -14.142F, 10.0F);
  expectSeen(eight, kHalf + kQuarter, -20.0F, 0.0F);
  eight.rotation = kQuarter;
  expectSeen(eight, kQuarter, 0.0F, 20.0F);

  // All points are on the edges, and it reaches the corners.
  Movement rectangle;
  rectangle.shape = MovementShape::Rectangle;
  rectangle.width = 20.0F;
  rectangle.height = 10.0F;
  float farthest = 0.0F;
  for (uint32_t i = 0; i < 1024; ++i) {
    const PanTilt position = rectangle.sample(Phase(i << 22), kRange);
    const float pan = panOf(position) * 3.14159265F / 180.0F;
    const float x = std::abs(tiltOf(position) * std::sin(pan));
    const float y = std::abs(tiltOf(position) * std::cos(pan));
    TEST_ASSERT_FLOAT_WITHIN(0.1F, 1.0F, std::max(x / 20.0F, y / 10.0F));
    farthest = std::max(farthest, tiltOf(position));
  }
  TEST_ASSERT_FLOAT_WITHIN(0.3F, 22.36F, farthest);

  Movement random = eight;
  random.shape = MovementShape::Random;
  random.rotation = 0;
  for (uint32_t i = 0; i < 1024; ++i) {
    const PanTilt position = random.sample(Phase(i << 22), kRange);
    const float pan = panOf(position) * 3.14159265F / 180.0F;
    const float x = tiltOf(position) * std::sin(pan) / 20.0F;
    const float y = tiltOf(position) * std::cos(pan) / 10.0F;
    TEST_ASSERT_LESS_OR_EQUAL_FLOAT(1.01F, std::hypot(x, y));
  }
}

static void test_too_large_shapes_keep_their_proportions() {
  Movement circle;
  circle.center = {0.0F, 45.0F};
  circle.width = circle.height = 44.0F;
  const Vector center = beamOf(0.0F, 45.0F);
  for (uint32_t i = 0; i < 16; ++i) {
    TEST_ASSERT_FLOAT_WITHIN(
        0.05F, 40.0F, degreesBetween(center, beamOf(circle.sample(Phase(i << 28), kRange))));
  }
}

static void expectAt(const Movement& movement, uint32_t phase, int pan, int tilt) {
  const PanTilt position = movement.sample(Phase(phase), kRange);
  TEST_ASSERT_INT_WITHIN(3, pan, position.pan);
  TEST_ASSERT_INT_WITHIN(3, tilt, position.tilt);
}

// Expects the light in this direction and distance from the center, in degrees.
static void expectOffset(const Movement& movement, uint32_t phase, float sideways, float outwards) {
  const Vector beam = beamOf(movement.sample(Phase(phase), kRange));
  // With the center at a right angle to the pan axis, sideways and outwards are
  // plain directions in space.
  const Vector center = beamOf(30.0F, 90.0F);
  const Vector side = beamOf(120.0F, 90.0F);
  const auto dot = [&](const Vector& other) {
    return beam[0] * other[0] + beam[1] * other[1] + beam[2] * other[2];
  };
  const float distance = degreesBetween(center, beam);
  TEST_ASSERT_FLOAT_WITHIN(0.05F, std::hypot(sideways, outwards), distance);
  const float length = std::hypot(dot(side), -beam[2]);
  if (length < 0.001F) return;
  TEST_ASSERT_FLOAT_WITHIN(0.05F, sideways, dot(side) / length * distance);
  TEST_ASSERT_FLOAT_WITHIN(0.05F, outwards, -beam[2] / length * distance);
}

static void test_line_swings_back_and_forth() {
  Movement line = shaped(MovementShape::Line);
  expectOffset(line, 0, 20.0F, 0.0F);
  expectOffset(line, kQuarter, 0.0F, 0.0F);
  expectOffset(line, kHalf, -20.0F, 0.0F);
  line.rotation = kQuarter;  // upright, still with the width
  expectOffset(line, 0, 0.0F, 20.0F);
  line.rotation = kQuarter / 2;
  expectOffset(line, 0, 14.142F, 14.142F);
}

static void test_eight_crosses_the_center() {
  Movement eight = shaped(MovementShape::Eight);
  expectOffset(eight, 0, 0.0F, 0.0F);
  expectOffset(eight, kQuarter / 2, 14.142F, 10.0F);
  expectOffset(eight, kQuarter, 20.0F, 0.0F);
  expectOffset(eight, kHalf, 0.0F, 0.0F);
  expectOffset(eight, kHalf + kQuarter / 2, -14.142F, 10.0F);
  eight.rotation = kQuarter;
  expectOffset(eight, kQuarter, 0.0F, 20.0F);
}

static void test_rectangle_reaches_its_corners() {
  const Movement rectangle = shaped(MovementShape::Rectangle);
  expectOffset(rectangle, 0, 20.0F, 10.0F);
  expectOffset(rectangle, kQuarter / 2, 0.0F, 10.0F);
  expectOffset(rectangle, kQuarter, -20.0F, 10.0F);
  expectOffset(rectangle, kHalf, -20.0F, -10.0F);
  expectOffset(rectangle, kHalf + kQuarter, 20.0F, -10.0F);
}

static void test_star_has_five_tips_at_the_same_distance() {
  Movement star = shaped(MovementShape::Star);
  star.height = star.width;
  expectOffset(star, 0, 0.0F, 20.0F);
  const Vector center = beamOf(30.0F, 90.0F);
  for (uint32_t tip = 0; tip < 5; ++tip) {
    const Phase phase(858993459U * tip + (tip > 0 ? 1U : 0U));
    TEST_ASSERT_FLOAT_WITHIN(0.05F, 20.0F,
                             degreesBetween(center, beamOf(star.sample(phase, kRange))));
  }
}

static void test_random_depends_only_on_the_seed() {
  const Movement random = shaped(MovementShape::Random);
  Movement other = random;
  other.seed = 8;
  int differences = 0;
  float minPan = 360.0F;
  float maxPan = -360.0F;
  for (uint32_t i = 0; i < 160; ++i) {
    const Phase phase(i * 26843545U);
    const PanTilt a = random.sample(phase, kRange);
    const PanTilt b = Movement(random).sample(phase, kRange);
    TEST_ASSERT_EQUAL_UINT16(a.pan, b.pan);
    TEST_ASSERT_EQUAL_UINT16(a.tilt, b.tilt);
    TEST_ASSERT_FLOAT_WITHIN(20.5F, 30.0F, panOf(a));
    TEST_ASSERT_FLOAT_WITHIN(10.1F, 90.0F, tiltOf(a));
    minPan = std::min(minPan, panOf(a));
    maxPan = std::max(maxPan, panOf(a));
    if (std::abs(panOf(a) - panOf(other.sample(phase, kRange))) > 0.5F) ++differences;
  }
  TEST_ASSERT_GREATER_THAN_INT(80, differences);
  TEST_ASSERT_GREATER_THAN_FLOAT(20.0F, maxPan - minPan);  // uses the size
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
    PanTilt last = movement.sample(Phase(0xFFFFFFFFU), kRange);
    for (uint32_t step = 0; step <= kSteps; ++step) {
      const PanTilt next = movement.sample(Phase(step * (0xFFFFFFFFU / kSteps)), kRange);
      TEST_ASSERT_INT_WITHIN(250, last.pan, next.pan);
      TEST_ASSERT_INT_WITHIN(250, last.tilt, next.tilt);
      last = next;
    }
  }
}

// Speed changes at any time must not make light or movement jump.
static void test_changing_speed_every_frame_never_jumps() {
  Movement circle;
  circle.center = {0.0F, 90.0F};
  circle.width = circle.height = 40.0F;
  const ColorGradient gradient = redToBlue();
  const float speeds[] = {0.05F, 1.0F, 0.0F, 0.7F, -1.0F, 0.3F};
  constexpr float kMaxSpeed = 1.0F;
  constexpr uint32_t kFrameMs = 25;
  // Highest possible change per frame: circumference and two full fades. At the
  // edges of the circle, pan turns up to 1 / cos(40°) times as fast.
  const float circumference = 6.2832F * 40.0F / 270.0F * 65535.0F / 0.766F;
  const int maxMove = static_cast<int>(circumference * kMaxSpeed * 0.025F) + 2;
  const int maxFade = static_cast<int>(2.0F * 65535.0F * kMaxSpeed * 0.025F) + 2;

  Phase phase;
  PanTilt position = circle.sample(phase, kRange);
  Rgb color = gradient.sample(phase);
  for (int frame = 0; frame < 4000; ++frame) {
    phase.advance(kFrameMs, speeds[frame % 6]);
    const PanTilt nextPosition = circle.sample(phase, kRange);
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
  RUN_TEST(test_circle_is_round_with_every_head);
  RUN_TEST(test_movement_stays_inside_the_range_of_the_head);
  RUN_TEST(test_no_shape_needs_a_jump_near_the_pan_axis);
  RUN_TEST(test_circle_around_the_pan_axis);
  RUN_TEST(test_circle_with_the_pan_axis_inside_is_still_round);
  RUN_TEST(test_line_goes_through_the_pan_axis);
  RUN_TEST(test_shapes_around_the_pan_axis_keep_their_form);
  RUN_TEST(test_too_large_shapes_keep_their_proportions);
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

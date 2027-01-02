// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace uniglow {

// A continuous position within a repeating cycle. The full 32-bit range is one
// cycle, so it wraps without a jump. Changing the speed only affects how far
// the next step goes, never the current position.
class Phase {
 public:
  constexpr Phase() = default;
  constexpr explicit Phase(uint32_t value) : value_(value) {}

  // A negative speed runs backwards. Speeds that are not finite are ignored.
  void advance(uint32_t elapsedMs, float cyclesPerSecond);

  constexpr uint32_t value() const { return value_; }
  constexpr Phase shifted(uint32_t offset) const { return Phase(value_ + offset); }

 private:
  uint32_t value_ = 0;
};

// How an effect is distributed among its fixtures. The values are not stored,
// only the names are.
enum class Spread : uint8_t {
  Same,       // all together
  Row,        // one after the other
  Center,     // from the center to both ends
  Alternate,  // every second one is half a cycle behind
  Random,     // irregular, but always the same for the same position
};

constexpr size_t kSpreadCount = 5;

// The shift within the cycle for one of count fixtures. Whoever follows later
// is behind.
uint32_t spreadOffset(Spread spread, uint32_t position, uint32_t count);

// The same for effects that switch: how many of its steps the fixture is behind.
// Whole steps keep all changes on the beat.
uint32_t spreadSteps(Spread spread, uint32_t position, uint32_t count, uint32_t steps);

struct Rgb {
  uint16_t red = 0;
  uint16_t green = 0;
  uint16_t blue = 0;
};

constexpr size_t kMaxGradientColors = 4;

// Fades through a list of colors and back to the first one.
struct ColorGradient {
  std::array<Rgb, kMaxGradientColors> colors{};
  uint8_t colorCount = 0;  // 1..kMaxGradientColors
  float cyclesPerSecond = 0.1F;
  // Not 0: follows the music. Every color is reached on a beat, and only the
  // sign of cyclesPerSecond matters.
  uint8_t beatsPerColor = 0;

  // Without beats, the speed may still follow the tempo of the music.
  bool followsTempo = true;
  Spread spread = Spread::Same;
  bool wholeFixtures = false;  // all sections of a fixture do the same

  bool isValid() const;
  Rgb sample(Phase phase) const;

  // The given speed, limited so that the gradient flashes at most maxFlashHz
  // times per second. One flash takes two color changes: on and off.
  float limitedSpeed(float speed, float maxFlashHz) const;
};

struct PanTilt {
  uint16_t pan = 0;
  uint16_t tilt = 0;
};

// How far a head turns between the lowest and the highest DMX value, in
// degrees. In the middle of the tilt range, the light points along the pan axis.
struct MotionRange {
  static constexpr uint16_t kMin = 10;
  static constexpr uint16_t kMax = 1080;

  uint16_t pan = 540;
  uint16_t tilt = 270;

  constexpr bool isValid() const {
    return pan >= kMin && pan <= kMax && tilt >= kMin && tilt <= kMax;
  }
  constexpr bool operator==(const MotionRange& other) const {
    return pan == other.pan && tilt == other.tilt;
  }
};

// A direction of the light in degrees, the same for all heads.
struct Direction {
  float pan = 0.0F;    // from the middle of the pan range
  float tilt = 0.0F;  // from the pan axis
};

// The path of a movement. The values are not stored, only the names are.
enum class MovementShape : uint8_t {
  Circle,     // or an ellipse if the radii differ
  Line,       // back and forth along the width, slower at the ends
  Eight,      // lying on its side
  Rectangle,  // each edge takes a quarter of the cycle
  Star,       // the outline, with five tips
  Random,     // smoothly past kRandomPoints random positions
  Points,     // from one chosen position to the next
};

constexpr size_t kMovementShapeCount = 7;
constexpr size_t kMinMovementPoints = 2;
constexpr size_t kMaxMovementPoints = 8;
constexpr uint32_t kRandomPoints = 16;

// Moves the light along a closed path. Its shape is computed as seen from the
// head and then turned into pan and tilt, so it looks the same with every head.
// Parts outside the movement range are cut off at the limit.
//
// Close to the pan axis, pan would have to jump. So there are three ways:
//  - Around the axis, if the shape encloses it. No head can turn on forever, so
//    it goes one round forwards and one back.
//  - Through the axis, if the center is there and the shape is open or crosses
//    its center. Then tilt goes on to the other side instead of turning pan.
//  - Beside the axis. The shape gets smaller if it would come too close.
struct Movement {
  static constexpr uint16_t kMaxHold = 58982;  // 90 %
  static constexpr float kMaxPan = 180.0F;     // of the center, to both sides
  static constexpr float kMaxTilt = 135.0F;    // of the center
  static constexpr float kMaxSize = 60.0F;
  static constexpr float kAxisDistance = 5.0F;
  // Small shapes with a center closer than this move onto the axis.
  static constexpr float kNearAxis = 10.0F;

  Direction center{};
  // In degrees from the center to the edge.
  float width = 15.0F;   // around the pan axis
  float height = 15.0F;  // away from the pan axis
  float cyclesPerSecond = 0.1F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  // With MovementShape::Points, each point takes this many beats.
  uint16_t beatsPerCycle = 0;

  MovementShape shape = MovementShape::Circle;
  uint32_t rotation = 0;  // counterclockwise, the full range is one turn
  uint16_t seed = 0;      // only for Random: the same seed gives the same path

  // Only for Points, which uses neither center, size nor rotation.
  // These are shares of the movement range, not degrees.
  uint8_t pointCount = 0;
  uint16_t hold = 0;  // share of the time to rest at each point, 65536 is all of it
  std::array<PanTilt, kMaxMovementPoints> points{};

  // Without beats, the speed may still follow the tempo of the music.
  bool followsTempo = true;
  Spread spread = Spread::Same;
  bool wholeFixtures = false;  // all sections of a fixture do the same

  bool isValid() const;
  PanTilt sample(Phase phase, const MotionRange& range) const;

  // Two if the light goes around the pan axis and back, otherwise one.
  uint32_t roundsPerCycle() const;

  // The parts of a cycle that take beatsPerCycle beats each.
  uint32_t beatSteps() const;
};

// How the brightness changes. The values are not stored, only the names are.
enum class DimmerShape : uint8_t {
  Sine,  // Sine and Triangle are brightest at the start, which can be a beat
  Triangle,
  RampUp,    // gets brighter, then jumps back
  RampDown,  // jumps to the maximum, then gets darker
  Pulse,     // on and off, with soft or hard edges
  Chase,     // from fixture to fixture
};

constexpr size_t kDimmerShapeCount = 6;

// The order in which a chase lights up its fixtures.
enum class ChasePattern : uint8_t {
  Forward,    // from the first to the last one
  Bounce,     // there and back
  Center,     // from the center to both ends
  Alternate,  // every second one, then the others
  Fill,       // one after the other until all are lit, then dark
};

constexpr size_t kChasePatternCount = 5;

// Changes the brightness between two levels.
struct DimmerEffect {
  static constexpr uint16_t kMaxHold = 58982;  // 90 %

  DimmerShape shape = DimmerShape::Sine;
  uint16_t low = 0;
  uint16_t high = 65535;
  // With Chase, both speeds are for one step instead of a whole cycle.
  float cyclesPerSecond = 0.5F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  uint16_t beatsPerCycle = 0;

  uint16_t hold = 32768;  // only for Pulse: share of the cycle until the light goes out
  // Softness of the edges of Pulse and Chase, 65535 is as soft as possible.
  uint16_t fade = 0;

  // Only for Chase.
  ChasePattern pattern = ChasePattern::Forward;
  uint8_t width = 1;  // how many fixtures are lit together, with Center on each side

  // Without beats, the speed may still follow the tempo of the music.
  bool followsTempo = true;
  Spread spread = Spread::Same;
  bool wholeFixtures = false;  // all sections of a fixture do the same

  bool isValid() const;

  // position: place of the fixture among the count fixtures with this effect.
  // Only Chase uses it.
  uint16_t sample(Phase phase, uint32_t position = 0, uint32_t count = 1) const;

  // The steps of a cycle, 1 for everything but Chase.
  uint32_t steps(uint32_t count) const;

  // The highest speed at which nothing flashes more often than maxFlashHz. In a
  // chase, one flash takes two steps: on and off.
  float maxSpeed(float maxFlashHz) const;
};

}  // namespace uniglow

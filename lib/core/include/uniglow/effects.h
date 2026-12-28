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

// The path of a movement. The values are not stored, only the names are.
enum class MovementShape : uint8_t {
  Circle,     // or an ellipse if the radii differ
  Line,       // back and forth along the pan radius, slower at the ends
  Eight,      // lying on its side
  Rectangle,  // each edge takes a quarter of the cycle
  Star,       // five points, drawn in one go
  Random,     // smoothly past kRandomPoints random positions
  Points,     // from one chosen position to the next
};

constexpr size_t kMovementShapeCount = 7;
constexpr size_t kMinMovementPoints = 2;
constexpr size_t kMaxMovementPoints = 8;
constexpr uint32_t kRandomPoints = 16;

// Moves pan and tilt along a closed path. Parts outside the movement range are
// cut off at the limit.
struct Movement {
  static constexpr uint16_t kMaxHold = 58982;  // 90 %

  PanTilt center{32768, 32768};
  uint16_t panRadius = 8192;
  uint16_t tiltRadius = 8192;
  float cyclesPerSecond = 0.1F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  // With MovementShape::Points, each point takes this many beats.
  uint16_t beatsPerCycle = 0;

  MovementShape shape = MovementShape::Circle;
  uint32_t rotation = 0;  // counterclockwise, the full range is one turn
  uint16_t seed = 0;      // only for Random: the same seed gives the same path

  // Only for Points, which uses neither center, radius nor rotation.
  uint8_t pointCount = 0;
  uint16_t hold = 0;  // share of the time to rest at each point, 65536 is all of it
  std::array<PanTilt, kMaxMovementPoints> points{};

  bool isValid() const;
  PanTilt sample(Phase phase) const;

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
};

constexpr size_t kDimmerShapeCount = 5;

// Changes the brightness between two levels.
struct DimmerEffect {
  static constexpr uint16_t kMaxHold = 58982;  // 90 %

  DimmerShape shape = DimmerShape::Sine;
  uint16_t low = 0;
  uint16_t high = 65535;
  float cyclesPerSecond = 0.5F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  uint16_t beatsPerCycle = 0;

  // Only for Pulse.
  uint16_t hold = 32768;  // share of the cycle until the light goes out again
  uint16_t fade = 0;      // softness of the edges, 65535 is as soft as possible

  bool isValid() const;
  uint16_t sample(Phase phase) const;

  // The highest speed at which nothing flashes more often than maxFlashHz.
  float maxSpeed(float maxFlashHz) const;
};

}  // namespace uniglow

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

// Moves in a circle, or in an ellipse if the radii differ. Parts outside the
// movement range are cut off at the limit.
struct CircleMovement {
  PanTilt center{32768, 32768};
  uint16_t panRadius = 8192;
  uint16_t tiltRadius = 8192;
  float cyclesPerSecond = 0.1F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  uint16_t beatsPerCycle = 0;

  bool isValid() const;
  PanTilt sample(Phase phase) const;
};

}  // namespace uniglow

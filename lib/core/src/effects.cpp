// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/effects.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr float kCycle = 4294967296.0F;  // 2^32

// fraction: 0..65535 (just below 1)
uint16_t interpolate(uint16_t from, uint16_t to, uint32_t fraction) {
  const int64_t difference = int64_t{to} - from;
  return static_cast<uint16_t>(from + difference * fraction / 65536);
}

}  // namespace

void Phase::advance(uint32_t elapsedMs, float cyclesPerSecond) {
  if (!std::isfinite(cyclesPerSecond)) return;
  const float cycles = static_cast<float>(elapsedMs) / 1000.0F * cyclesPerSecond;
  if (!std::isfinite(cycles)) return;
  const float fraction = std::fmod(cycles, 1.0F);  // -1..1, whole cycles change nothing
  value_ += static_cast<uint32_t>(static_cast<int64_t>(fraction * kCycle));
}

bool ColorGradient::isValid() const {
  return colorCount >= 1 && colorCount <= colors.size() && std::isfinite(cyclesPerSecond);
}

Rgb ColorGradient::sample(Phase phase) const {
  if (colorCount < 1 || colorCount > colors.size()) return {};
  // The upper 32 bits are the color index, the lower ones the way to the next.
  const uint64_t position = uint64_t{phase.value()} * colorCount;
  const size_t index = static_cast<size_t>(position >> 32);
  const uint32_t fraction = static_cast<uint32_t>(position & 0xFFFFFFFFU) >> 16;
  const Rgb& from = colors[index];
  const Rgb& to = colors[(index + 1) % colorCount];
  return {interpolate(from.red, to.red, fraction), interpolate(from.green, to.green, fraction),
          interpolate(from.blue, to.blue, fraction)};
}

float ColorGradient::limitedSpeed(float speed, float maxFlashHz) const {
  if (!std::isfinite(speed) || !std::isfinite(maxFlashHz) || maxFlashHz <= 0.0F) return 0.0F;
  if (colorCount < 2) return speed;
  const float limit = maxFlashHz * 2.0F / static_cast<float>(colorCount);
  return std::clamp(speed, -limit, limit);
}

bool CircleMovement::isValid() const { return std::isfinite(cyclesPerSecond); }

PanTilt CircleMovement::sample(Phase phase) const {
  constexpr float kTwoPi = 6.28318530718F;
  const float angle = static_cast<float>(phase.value()) / kCycle * kTwoPi;
  const auto axis = [](uint16_t middle, uint16_t radius, float direction) {
    const float value = static_cast<float>(middle) + static_cast<float>(radius) * direction;
    return static_cast<uint16_t>(std::lround(std::clamp(value, 0.0F, 65535.0F)));
  };
  return {axis(center.pan, panRadius, std::cos(angle)),
          axis(center.tilt, tiltRadius, std::sin(angle))};
}

}  // namespace uniglow

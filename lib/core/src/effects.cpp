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

// A position relative to the center, before it gets its size.
struct Offset {
  float pan = 0.0F;
  float tilt = 0.0F;
};

constexpr float kTwoPi = 6.28318530718F;

float angleOf(uint32_t phase) { return static_cast<float>(phase) / kCycle * kTwoPi; }

// Where a phase is between equally long steps.
struct Step {
  uint32_t index;
  float fraction;  // 0..1
};

Step stepAt(Phase phase, uint32_t count) {
  const uint64_t position = uint64_t{phase.value()} * count;
  return {static_cast<uint32_t>(position >> 32),
          static_cast<float>(position & 0xFFFFFFFFU) / kCycle};
}

float mix(float from, float to, float fraction) { return from + (to - from) * fraction; }

template <size_t N>
Offset alongEdges(const std::array<Offset, N>& corners, Phase phase) {
  const Step step = stepAt(phase, N);
  const Offset& from = corners[step.index];
  const Offset& to = corners[(step.index + 1) % N];
  return {mix(from.pan, to.pan, step.fraction), mix(from.tilt, to.tilt, step.fraction)};
}

// The preview in web/js/movement.js computes the same positions.
Offset randomPoint(uint16_t seed, uint32_t index) {
  uint32_t bits = uint32_t{seed} * kRandomPoints + index % kRandomPoints + 1;
  for (int round = 0; round < 3; ++round) bits = (bits ^ bits >> 15) * 0x9E3779B1U;
  bits ^= bits >> 16;
  return {static_cast<float>(bits & 0xFFFFU) / 32767.5F - 1.0F,
          static_cast<float>(bits >> 16) / 32767.5F - 1.0F};
}

// A curve through b and c (Catmull-Rom), without a stop or a bend at them.
float curve(float a, float b, float c, float d, float t) {
  const float value =
      b + 0.5F * t * (c - a + t * (2.0F * a - 5.0F * b + 4.0F * c - d + t * (3.0F * (b - c) + d - a)));
  return std::clamp(value, -1.0F, 1.0F);
}

Offset alongRandomPoints(uint16_t seed, Phase phase) {
  const Step step = stepAt(phase, kRandomPoints);
  const Offset a = randomPoint(seed, step.index + kRandomPoints - 1);
  const Offset b = randomPoint(seed, step.index);
  const Offset c = randomPoint(seed, step.index + 1);
  const Offset d = randomPoint(seed, step.index + 2);
  return {curve(a.pan, b.pan, c.pan, d.pan, step.fraction),
          curve(a.tilt, b.tilt, c.tilt, d.tilt, step.fraction)};
}

// Tips of a star with radius 1, in the order in which a pen draws them.
constexpr std::array<Offset, 5> kStar{{{0.0F, 1.0F},
                                       {-0.58778525F, -0.80901699F},
                                       {0.95105652F, 0.30901699F},
                                       {-0.95105652F, 0.30901699F},
                                       {0.58778525F, -0.80901699F}}};
constexpr std::array<Offset, 4> kRectangle{
    {{1.0F, 1.0F}, {-1.0F, 1.0F}, {-1.0F, -1.0F}, {1.0F, -1.0F}}};

Offset shapeAt(const Movement& movement, Phase phase) {
  const float angle = angleOf(phase.value());
  switch (movement.shape) {
    case MovementShape::Line:
      return {std::cos(angle), 0.0F};
    case MovementShape::Eight:
      return {std::sin(angle), std::sin(2.0F * angle)};
    case MovementShape::Rectangle:
      return alongEdges(kRectangle, phase);
    case MovementShape::Star:
      return alongEdges(kStar, phase);
    case MovementShape::Random:
      return alongRandomPoints(movement.seed, phase);
    case MovementShape::Circle:
    case MovementShape::Points:
      break;
  }
  return {std::cos(angle), std::sin(angle)};
}

uint16_t toValue(float value) {
  return static_cast<uint16_t>(std::lround(std::clamp(value, 0.0F, 65535.0F)));
}

// Rests at a point first, so that the next one is reached at the end of the
// step, on the beat. Backwards, a step runs from its end to its start.
PanTilt alongPoints(const Movement& movement, Phase phase) {
  if (movement.pointCount < 1 || movement.pointCount > movement.points.size()) {
    return movement.center;
  }
  const Step step = stepAt(phase, movement.pointCount);
  const PanTilt& from = movement.points[step.index];
  const PanTilt& to = movement.points[(step.index + 1) % movement.pointCount];
  const float travel =
      1.0F - static_cast<float>(std::min(movement.hold, Movement::kMaxHold)) / 65536.0F;
  const bool backwards = movement.cyclesPerSecond < 0.0F;
  const float start = backwards ? 0.0F : 1.0F - travel;
  const float way = std::clamp((step.fraction - start) / travel, 0.0F, 1.0F);
  const float eased = way * way * (3.0F - 2.0F * way);
  return {toValue(mix(from.pan, to.pan, eased)), toValue(mix(from.tilt, to.tilt, eased))};
}

// Brightness of a wave, 0..1.
float waveLevel(const DimmerEffect& effect, Phase phase) {
  const float position = static_cast<float>(phase.value()) / kCycle;
  switch (effect.shape) {
    case DimmerShape::Triangle:
      return std::abs(1.0F - 2.0F * position);
    case DimmerShape::RampUp:
      return position;
    case DimmerShape::RampDown:
      return 1.0F - position;
    case DimmerShape::Pulse: {
      const float hold = static_cast<float>(effect.hold) / 65536.0F;
      const float edge =
          static_cast<float>(effect.fade) / 65535.0F * std::min(hold, 1.0F - hold);
      if (position < edge) return position / edge;
      if (position < hold) return 1.0F;
      if (position < hold + edge) return 1.0F - (position - hold) / edge;
      return 0.0F;
    }
    case DimmerShape::Chase:
    case DimmerShape::Sine:
      break;
  }
  return 0.5F + 0.5F * std::cos(angleOf(phase.value()));
}

// Distance from the center: 0 for the one or two fixtures in the middle.
uint32_t ringOf(uint32_t position, uint32_t count) {
  const uint32_t half = count / 2;
  if (position < half) return half - 1 + count % 2 - position;
  return position - half;
}

bool isLit(const DimmerEffect& effect, uint32_t step, uint32_t position, uint32_t count) {
  const uint32_t width = std::max<uint32_t>(effect.width, 1);
  const uint32_t steps = effect.steps(count);
  switch (effect.pattern) {
    case ChasePattern::Bounce: {
      const uint32_t lit = std::min(width, count);
      const uint32_t first = step <= count - lit ? step : steps - step;
      return position >= first && position - first < lit;
    }
    case ChasePattern::Center:
      return (step + steps - ringOf(position, count)) % steps < width;
    case ChasePattern::Alternate:
      return position / width % 2 == step;
    case ChasePattern::Fill:
      return position < step * width;
    case ChasePattern::Forward:
      break;
  }
  return (step + steps - position) % steps < width;
}

// Fades over from the previous step first, so that a step begins on a beat.
float chaseLevel(const DimmerEffect& effect, Phase phase, uint32_t position, uint32_t count) {
  if (position >= count) return 0.0F;
  const uint32_t steps = effect.steps(count);
  const Step step = stepAt(phase, steps);
  const float now = isLit(effect, step.index, position, count) ? 1.0F : 0.0F;
  const float fade = static_cast<float>(effect.fade) / 65535.0F;
  if (step.fraction >= fade) return now;
  const uint32_t previous = (step.index + steps - 1) % steps;
  const float before = isLit(effect, previous, position, count) ? 1.0F : 0.0F;
  return mix(before, now, step.fraction / fade);
}

}  // namespace

void Phase::advance(uint32_t elapsedMs, float cyclesPerSecond) {
  if (!std::isfinite(cyclesPerSecond)) return;
  const float cycles = static_cast<float>(elapsedMs) / 1000.0F * cyclesPerSecond;
  if (!std::isfinite(cycles)) return;
  const float fraction = std::fmod(cycles, 1.0F);  // -1..1, whole cycles change nothing
  value_ += static_cast<uint32_t>(static_cast<int64_t>(fraction * kCycle));
}

uint32_t spreadOffset(Spread spread, uint32_t position, uint32_t count) {
  if (position >= count) return 0;
  const auto behind = [](uint32_t step, uint32_t steps) {
    return static_cast<uint32_t>((uint64_t{(steps - step) % steps} << 32) / steps);
  };
  switch (spread) {
    case Spread::Row:
      return behind(position, count);
    case Spread::Center:
      return behind(ringOf(position, count), (count + 1) / 2);
    case Spread::Alternate:
      return behind(position % 2, 2);
    case Spread::Random:
      return (position + 1) * 0x9E3779B1U;  // golden ratio: well apart from each other
    case Spread::Same:
      break;
  }
  return 0;
}

bool ColorGradient::isValid() const {
  return static_cast<size_t>(spread) < kSpreadCount && colorCount >= 1 && colorCount <= colors.size() && std::isfinite(cyclesPerSecond);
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

bool Movement::isValid() const {
  return std::isfinite(cyclesPerSecond) && static_cast<size_t>(shape) < kMovementShapeCount &&
         static_cast<size_t>(spread) < kSpreadCount &&
         hold <= kMaxHold && pointCount <= points.size() &&
         (shape != MovementShape::Points || pointCount >= kMinMovementPoints);
}

uint32_t Movement::beatSteps() const {
  return shape == MovementShape::Points ? pointCount : 1;
}

PanTilt Movement::sample(Phase phase) const {
  if (shape == MovementShape::Points) return alongPoints(*this, phase);
  Offset offset = shapeAt(*this, phase);
  offset.pan *= static_cast<float>(panRadius);
  offset.tilt *= static_cast<float>(tiltRadius);
  if (rotation != 0) {
    const float angle = angleOf(rotation);
    const float cosine = std::cos(angle);
    const float sine = std::sin(angle);
    offset = {offset.pan * cosine - offset.tilt * sine, offset.pan * sine + offset.tilt * cosine};
  }
  return {toValue(static_cast<float>(center.pan) + offset.pan),
          toValue(static_cast<float>(center.tilt) + offset.tilt)};
}

bool DimmerEffect::isValid() const {
  return std::isfinite(cyclesPerSecond) && static_cast<size_t>(shape) < kDimmerShapeCount &&
         static_cast<size_t>(spread) < kSpreadCount &&
         hold <= kMaxHold && static_cast<size_t>(pattern) < kChasePatternCount && width > 0;
}

uint16_t DimmerEffect::sample(Phase phase, uint32_t position, uint32_t count) const {
  const float level = shape == DimmerShape::Chase ? chaseLevel(*this, phase, position, count)
                                                  : waveLevel(*this, phase);
  return toValue(mix(static_cast<float>(low), static_cast<float>(high), level));
}

uint32_t DimmerEffect::steps(uint32_t count) const {
  if (shape != DimmerShape::Chase || count == 0) return 1;
  const uint32_t lit = std::clamp<uint32_t>(width, 1, count);
  switch (pattern) {
    case ChasePattern::Bounce:
      return std::max<uint32_t>(2 * (count - lit), 1);
    case ChasePattern::Center:
      return (count + 1) / 2;
    case ChasePattern::Alternate:
      return 2;
    case ChasePattern::Fill:
      return (count + lit - 1) / lit + 1;  // the first step is dark
    case ChasePattern::Forward:
      break;
  }
  return count;
}

float DimmerEffect::maxSpeed(float maxFlashHz) const {
  if (!std::isfinite(maxFlashHz) || maxFlashHz <= 0.0F) return 0.0F;
  return shape == DimmerShape::Chase ? maxFlashHz * 2.0F : maxFlashHz;
}

}  // namespace uniglow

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

// The outline of a star with radius 1. Every second corner is a tip.
constexpr std::array<Offset, 10> kStar{{{0.0F, 1.0F},
                                        {-0.22451399F, 0.30901699F},
                                        {-0.95105652F, 0.30901699F},
                                        {-0.36327126F, -0.11803399F},
                                        {-0.58778525F, -0.80901699F},
                                        {0.0F, -0.38196601F},
                                        {0.58778525F, -0.80901699F},
                                        {0.36327126F, -0.11803399F},
                                        {0.95105652F, 0.30901699F},
                                        {0.22451399F, 0.30901699F}}};
constexpr float kStarInnerRadius = 0.38196601F;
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
    return {32768, 32768};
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

constexpr float kHalfTurn = 180.0F;
constexpr float kQuarterTurn = 90.0F;

float toRadians(float degrees) { return degrees * (kTwoPi / 360.0F); }
float toDegrees(float radians) { return radians * (360.0F / kTwoPi); }

// How far the shape gets from its center at most, in degrees.
float reachOf(const Movement& movement) {
  switch (movement.shape) {
    case MovementShape::Line:
      return movement.width;
    case MovementShape::Circle:
    case MovementShape::Star:
      return std::max(movement.width, movement.height);
    default:
      return std::hypot(movement.width, movement.height);
  }
}

// How a movement gets along with the pan axis, see Movement. The preview in
// web/js/movement.js decides the same.
struct Route {
  enum class Way : uint8_t { Beside, Through, Around };
  Way way = Way::Beside;
  float tilt = 0.0F;  // of the center
  float width = 0.0F;
  float height = 0.0F;
};

Route routeOf(const Movement& movement) {
  Route route{Route::Way::Beside, movement.center.tilt, movement.width, movement.height};
  // In a very flat shape around the axis, the head would have to turn too fast.
  const float least = std::max(movement.width, movement.height) * 0.2F;
  const auto widen = [&] {
    route.width = std::max(route.width, least);
    route.height = std::max(route.height, least);
  };
  const float smaller = std::min(movement.width, movement.height);
  const bool isStar = movement.shape == MovementShape::Star;
  const bool isLoop = isStar || movement.shape == MovementShape::Circle ||
                      movement.shape == MovementShape::Rectangle;
  const float innerRadius = isStar ? smaller * kStarInnerRadius : smaller;
  if (isLoop && innerRadius >= route.tilt + Movement::kAxisDistance) {
    route.way = Route::Way::Around;
    widen();
    return route;
  }
  if (route.tilt < Movement::kNearAxis) {
    route.way = isLoop ? Route::Way::Around : Route::Way::Through;
    route.tilt = 0.0F;
    if (movement.shape != MovementShape::Line) widen();
    return route;
  }
  const float reach = reachOf(movement);
  const float space = std::min(route.tilt, kHalfTurn - route.tilt) - Movement::kAxisDistance;
  if (reach > space) {
    route.width *= space / reach;
    route.height *= space / reach;
  }
  return route;
}

// Goes from the center into the direction of the offset, as far as it is long.
// The pan axis is z, and the center is above x.
Direction directionAt(const Direction& center, const Offset& offset) {
  const float distance = toRadians(std::hypot(offset.pan, offset.tilt));
  // sin(distance) / distance, for an offset that is still in degrees
  const float part = distance > 0.0F ? std::sin(distance) / distance : 1.0F;
  const float sideways = toRadians(offset.pan) * part;
  const float outwards = toRadians(offset.tilt) * part;
  const float ahead = std::cos(distance);
  const float sine = std::sin(toRadians(center.tilt));
  const float cosine = std::cos(toRadians(center.tilt));
  const float x = sine * ahead + cosine * outwards;
  const float z = cosine * ahead - sine * outwards;
  return {center.pan + toDegrees(std::atan2(sideways, x)),
          toDegrees(std::atan2(std::hypot(x, sideways), z))};
}

Offset rotated(const Offset& offset, float angle) {
  const float cosine = std::cos(angle);
  const float sine = std::sin(angle);
  return {offset.pan * cosine - offset.tilt * sine, offset.pan * sine + offset.tilt * cosine};
}

// The same as an angle in degrees, but the one that is closest to another.
float closestTo(float expected, float degrees) {
  return expected + std::remainder(degrees - expected, 360.0F);
}

// One round forwards and one back, slower where it turns around. The round is
// placed so that pan gets equally far to both sides of its range.
Direction around(const Movement& movement, const Route& route, Phase phase) {
  const float progress = (1.0F - std::cos(angleOf(phase.value()))) / 2.0F;
  // The angle of the shape at the start of its cycle, seen from its center.
  float start = 0.0F;
  if (movement.shape == MovementShape::Rectangle) start = kQuarterTurn / 2.0F;
  if (movement.shape == MovementShape::Star) start = kQuarterTurn;
  // Pan counts from the outside and the other way round.
  const float rotation = toDegrees(angleOf(movement.rotation));
  const float first = movement.center.pan + kQuarterTurn - rotation - start;
  const float turns = first / 360.0F + progress - 0.5F;

  const auto position = static_cast<int64_t>(turns * kCycle);
  Offset offset = shapeAt(movement, Phase(static_cast<uint32_t>(position)));
  offset.pan *= route.width;
  offset.tilt *= route.height;
  if (offset.pan == 0.0F && offset.tilt == 0.0F) return {movement.center.pan, 0.0F};
  const float expected = start + turns * 360.0F;
  const float angle = closestTo(expected, toDegrees(std::atan2(offset.tilt, offset.pan)));
  const Direction direction = directionAt({0.0F, route.tilt}, rotated(offset, toRadians(rotation)));
  return {movement.center.pan + closestTo(kQuarterTurn - angle - rotation, direction.pan),
          direction.tilt};
}

// Tilt is negative on the other side of the pan axis.
Direction through(const Movement& movement, const Route& route, Phase phase) {
  float distance = 0.0F;
  float angle = 0.0F;  // in the shape
  if (movement.shape == MovementShape::Random) {
    const Offset point = shapeAt(movement, phase);
    angle = point.pan * kQuarterTurn;
    // Up to the edge of the ellipse in this direction.
    const float across = std::hypot(route.height * std::cos(toRadians(angle)),
                                    route.width * std::sin(toRadians(angle)));
    if (across > 0.0F) distance = point.tilt * route.width * route.height / across;
  } else {
    const float turn = angleOf(phase.value());
    if (movement.shape == MovementShape::Eight) {
      const float slope = 2.0F * route.height * std::cos(turn);
      distance = std::sin(turn) * std::hypot(route.width, slope);
      angle = toDegrees(std::atan2(slope, route.width));
    } else {
      distance = std::cos(turn) * route.width;
    }
  }
  // Half a turn of pan is the same as tilting to the other side.
  const float pan = movement.center.pan + kQuarterTurn - toDegrees(angleOf(movement.rotation));
  const float halfTurns = std::round(pan / kHalfTurn);
  const bool isOdd = std::fmod(halfTurns, 2.0F) != 0.0F;
  return {pan - halfTurns * kHalfTurn - angle, isOdd ? -distance : distance};
}

Direction beside(const Movement& movement, const Route& route, Phase phase) {
  Offset offset = shapeAt(movement, phase);
  offset.pan *= route.width;
  offset.tilt *= route.height;
  return directionAt({movement.center.pan, route.tilt},
                     rotated(offset, angleOf(movement.rotation)));
}

uint16_t toValue(float degrees, uint16_t range) {
  return toValue((degrees / static_cast<float>(range) + 0.5F) * 65535.0F);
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

uint32_t spreadSteps(Spread spread, uint32_t position, uint32_t count, uint32_t steps) {
  if (position >= count || steps == 0) return 0;
  switch (spread) {
    case Spread::Row:
      return position % steps;
    case Spread::Center:
      return ringOf(position, count) % steps;
    case Spread::Alternate:
      return position % 2 * (steps / 2);
    case Spread::Random:
      return static_cast<uint32_t>(
          uint64_t{spreadOffset(spread, position, count)} * steps >> 32);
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
  const auto isWithin = [](float value, float low, float high) {
    return value >= low && value <= high;  // false for NaN
  };
  return isWithin(center.pan, -kMaxPan, kMaxPan) && isWithin(center.tilt, 0.0F, kMaxTilt) &&
         isWithin(width, 0.0F, kMaxSize) && isWithin(height, 0.0F, kMaxSize) &&
         std::isfinite(cyclesPerSecond) && static_cast<size_t>(shape) < kMovementShapeCount &&
         static_cast<size_t>(spread) < kSpreadCount &&
         hold <= kMaxHold && pointCount <= points.size() &&
         (shape != MovementShape::Points || pointCount >= kMinMovementPoints);
}

uint32_t Movement::beatSteps() const {
  return shape == MovementShape::Points ? pointCount : roundsPerCycle();
}

uint32_t Movement::roundsPerCycle() const {
  if (shape == MovementShape::Points) return 1;
  return routeOf(*this).way == Route::Way::Around ? 2 : 1;
}

PanTilt Movement::sample(Phase phase, const MotionRange& range) const {
  if (shape == MovementShape::Points) return alongPoints(*this, phase);
  const Route route = routeOf(*this);
  Direction direction;
  switch (route.way) {
    case Route::Way::Around:
      direction = around(*this, route, phase);
      break;
    case Route::Way::Through:
      direction = through(*this, route, phase);
      break;
    case Route::Way::Beside:
      direction = beside(*this, route, phase);
      break;
  }
  return {toValue(direction.pan, range.pan), toValue(direction.tilt, range.tilt)};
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

// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/beam_effect.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "uniglow/scenes.h"

namespace uniglow {

namespace {

uint32_t randomNumber(uint16_t seed, uint32_t step) {
  uint32_t bits = uint32_t{seed} * kRandomGoboSteps + step + 1;
  for (int round = 0; round < 3; ++round) bits = (bits ^ bits >> 15) * 0x9E3779B1U;
  return bits ^ bits >> 16;
}

// Each gobo differs from the one before. The last one also differs from the
// first one, which comes next.
uint32_t randomGobo(uint16_t seed, uint32_t step, uint32_t count) {
  const uint32_t first = randomNumber(seed, 0) % count;
  uint32_t gobo = first;
  for (uint32_t i = 1; i <= step; ++i) {
    const uint32_t before = gobo;
    gobo = (before + 1 + randomNumber(seed, i) % (count - 1)) % count;
    if (i == kRandomGoboSteps - 1 && gobo == first && count > 2) {
      do gobo = (gobo + 1) % count;
      while (gobo == before);
    }
  }
  return gobo;
}

}  // namespace

bool BeamEffect::isValid() const {
  if (!std::isfinite(cyclesPerSecond) || static_cast<size_t>(spread) >= kSpreadCount ||
      partOf(capability) != ScenePart::Beam) {
    return false;
  }
  if (capability == Capability::Gobo) {
    return goboCount >= kMinGoboSteps && goboCount <= gobos.size() &&
           static_cast<size_t>(order) < kGoboOrderCount;
  }
  return shape <= DimmerShape::RampDown;
}

uint32_t BeamEffect::steps() const {
  if (!hasSteps()) return 1;
  if (capability != Capability::Gobo) return 2;  // in and out
  const uint32_t count = std::max<uint32_t>(goboCount, kMinGoboSteps);
  switch (order) {
    case GoboOrder::Bounce:
      return 2 * (count - 1);
    case GoboOrder::Random:
      return kRandomGoboSteps;
    case GoboOrder::Forward:
      break;
  }
  return count;
}

uint16_t BeamEffect::sample(Phase phase, uint32_t position, uint32_t count) const {
  if (!hasSteps()) {
    DimmerEffect wave;
    wave.shape = shape;
    wave.low = low;
    wave.high = high;
    return wave.sample(phase.shifted(spreadOffset(spread, position, count)));
  }
  const uint32_t all = steps();
  const auto now = static_cast<uint32_t>(uint64_t{phase.value()} * all >> 32);
  const uint32_t step = (now + all - spreadSteps(spread, position, count, all)) % all;
  if (capability != Capability::Gobo) return step == 0 ? 1 : 0;
  const uint32_t length = std::max<uint32_t>(goboCount, kMinGoboSteps);
  uint32_t index = step;
  if (order == GoboOrder::Bounce && step >= length) index = all - step;
  if (order == GoboOrder::Random) index = randomGobo(seed, step, length);
  return static_cast<uint16_t>(index);
}

float BeamEffect::maxSpeed(float maxFlashHz) const {
  if (hasSteps()) return kMaxStepsPerSecond;
  if (capability != Capability::Iris) return std::numeric_limits<float>::infinity();
  return std::isfinite(maxFlashHz) ? std::max(maxFlashHz, 0.0F) : 0.0F;
}

}  // namespace uniglow

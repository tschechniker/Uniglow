// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/effects.h"
#include "uniglow/fixtures.h"

namespace uniglow {

constexpr size_t kMinGoboSteps = 2;
constexpr size_t kMaxGoboSteps = 8;
constexpr uint32_t kRandomGoboSteps = 32;

// The order in which an effect goes through its gobos. The values are not
// stored, only the names are.
enum class GoboOrder : uint8_t {
  Forward,  // from the first to the last one
  Bounce,   // there and back
  Random,   // never the same one twice in a row, repeats after kRandomGoboSteps
};

constexpr size_t kGoboOrderCount = 3;

// Changes one function of the beam, for all fixtures of a scene that have it:
//  - a gobo after the other
//  - the prism in and out
//  - everything else in a wave between two values
struct BeamEffect {
  // Gobo wheels and prisms are mechanical.
  static constexpr float kMaxStepsPerSecond = 2.0F;

  struct GoboStep {
    int8_t name = -1;   // index in Scene::gobos, or -1 to use the value
    uint8_t value = 0;  // raw DMX
  };

  Capability capability = Capability::Focus;

  // Only for waves, without Pulse and Chase.
  DimmerShape shape = DimmerShape::Sine;
  uint16_t low = 0;
  uint16_t high = kFullValue;

  // Only for the gobo.
  GoboOrder order = GoboOrder::Forward;
  uint16_t seed = 0;  // only for Random: the same seed gives the same order
  uint8_t goboCount = 0;
  std::array<GoboStep, kMaxGoboSteps> gobos{};

  // With gobos and the prism, both speeds are for one step instead of a cycle.
  float cyclesPerSecond = 0.1F;
  // Not 0: follows the music, and only the sign of cyclesPerSecond matters.
  uint16_t beatsPerCycle = 0;

  // Without beats, the speed may still follow the tempo of the music.
  bool followsTempo = true;
  Spread spread = Spread::Same;
  bool wholeFixtures = false;  // all sections of a fixture do the same

  // Does not check the names of the gobos.
  bool isValid() const;
  // True if it changes in steps instead of a wave.
  bool hasSteps() const { return isDiscrete(capability); }
  // The steps of a cycle, 1 for a wave.
  uint32_t steps() const;

  // The value for one of count fixtures. For the gobo, this is the index in gobos.
  uint16_t sample(Phase phase, uint32_t position = 0, uint32_t count = 1) const;

  // A closed iris is dark, so it may not open and close more often than maxFlashHz.
  float maxSpeed(float maxFlashHz) const;
};

}  // namespace uniglow

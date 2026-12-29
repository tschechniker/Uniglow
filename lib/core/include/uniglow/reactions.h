// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/tempo.h"

namespace uniglow {

// The speed follows the tempo of the music.
struct TempoSpeedConfig {
  bool enabled = true;
  float referenceBpm = 120.0F;  // tempo at which the speed stays unchanged
  float minFactor = 0.5F;
  float maxFactor = 2.0F;
  float minConfidence = 0.6F;
  uint32_t smoothingMs = 1000;  // time constant, 0 changes the speed at once
};

class TempoSpeedRule {
 public:
  explicit TempoSpeedRule(const TempoSpeedConfig& config = {}) : config_(config) {}

  // Keeps the current factor, so that the speed does not jump.
  void setConfig(const TempoSpeedConfig& config) { config_ = config; }

  // Returns the speed factor. It returns to 1, the base speed, without a tempo.
  // Effects decide on their own whether they use it.
  float update(const Tempo& tempo, uint32_t elapsedMs);

  float factor() const { return factor_; }

 private:
  float target(const Tempo& tempo) const;

  TempoSpeedConfig config_;
  float factor_ = 1.0F;
};

// How often the automation changes scenes, see LightJockey.
struct AutomationConfig {
  static constexpr uint32_t kShortestMs = 10000;
  static constexpr uint32_t kLongestMs = 3600000;

  uint32_t minLookMs = 90000;    // a new song changes nothing before that
  uint32_t maxLookMs = 300000;   // after that, the look changes without a new song
  uint32_t variationMs = 60000;  // between small changes within a look, 0 for none
  // A new song is assumed when AudioFeatures::soundChange reaches this value.
  // 0 turns it off.
  float minSoundChange = 0.5F;
  // Movement and brightness also change within a look when the energy of the
  // music does and other scenes fit it better.
  bool followEnergy = true;
};

struct EngineConfig {
  TempoSpeedConfig tempoSpeed{};
  AutomationConfig automation{};  // not used by the engine itself
  float maxFlashHz = 3.0F;
};

}  // namespace uniglow

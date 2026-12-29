// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/audio.h"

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

  // Returns the speed factor. It returns to 1, the base speed, in silence or
  // with an uncertain tempo. Effects decide on their own whether they use it.
  float update(const AudioFeatures& features, uint32_t elapsedMs);

  float factor() const { return factor_; }

 private:
  float target(const AudioFeatures& features) const;

  TempoSpeedConfig config_;
  float factor_ = 1.0F;
};

struct EngineConfig {
  TempoSpeedConfig tempoSpeed{};
  float maxFlashHz = 3.0F;
};

}  // namespace uniglow

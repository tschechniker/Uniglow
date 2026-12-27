// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/audio.h"

namespace uniglow {

// Rule 1: the speed follows the tempo of the music.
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

  // Returns the speed factor. It returns to 1, the base speed, in silence,
  // with an uncertain tempo or if the scene does not allow the rule.
  float update(const AudioFeatures& features, uint32_t elapsedMs, bool allowed);

  float factor() const { return factor_; }

 private:
  float target(const AudioFeatures& features, bool allowed) const;

  TempoSpeedConfig config_;
  float factor_ = 1.0F;
};

// Rule 2: the scene changes after a number of beats.
struct BeatSceneConfig {
  bool enabled = true;
  uint32_t beats = 32;
  uint32_t minDurationMs = 8000;  // at least kMinSceneDurationMs
};

// Lower bound for the configured duration, so that scene changes cannot flash.
constexpr uint32_t kMinSceneDurationMs = 1000;

class BeatSceneRule {
 public:
  explicit BeatSceneRule(const BeatSceneConfig& config = {}) : config_(config) {}

  void setConfig(const BeatSceneConfig& config) { config_ = config; }

  // Call when a scene starts, no matter why.
  void restart();

  // Returns true if the scene should change now. That only happens on a beat.
  bool update(const AudioFeatures& features, uint32_t elapsedMs, bool allowed);

 private:
  BeatSceneConfig config_;
  bool hasBeatCount_ = false;
  uint32_t lastBeatCount_ = 0;
  uint32_t beats_ = 0;
  uint32_t durationMs_ = 0;
};

}  // namespace uniglow

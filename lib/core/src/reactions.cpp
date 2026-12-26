// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/reactions.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace uniglow {

namespace {

uint32_t addSaturated(uint32_t a, uint32_t b) {
  return a + std::min(b, std::numeric_limits<uint32_t>::max() - a);
}

}  // namespace

float TempoSpeedRule::target(const AudioFeatures& features, bool allowed) const {
  constexpr float kBaseSpeed = 1.0F;
  if (!config_.enabled || !allowed || features.silence) return kBaseSpeed;
  // Written so that NaN also counts as uncertain.
  if (!(features.bpmConfidence >= config_.minConfidence)) return kBaseSpeed;
  if (!(features.bpm > 0.0F) || !(config_.referenceBpm > 0.0F)) return kBaseSpeed;
  const float factor = features.bpm / config_.referenceBpm;
  return std::isfinite(factor)
             ? std::max(config_.minFactor, std::min(factor, config_.maxFactor))
             : kBaseSpeed;
}

float TempoSpeedRule::update(const AudioFeatures& features, uint32_t elapsedMs, bool allowed) {
  const float goal = target(features, allowed);
  if (config_.smoothingMs == 0) {
    factor_ = goal;
  } else {
    const float step =
        1.0F - std::exp(-static_cast<float>(elapsedMs) / static_cast<float>(config_.smoothingMs));
    factor_ += (goal - factor_) * step;
  }
  return factor_;
}

void BeatSceneRule::restart() {
  beats_ = 0;
  durationMs_ = 0;
}

bool BeatSceneRule::update(const AudioFeatures& features, uint32_t elapsedMs, bool allowed) {
  uint32_t newBeats = hasBeatCount_ ? features.beatCount - lastBeatCount_ : 0;
  // A counter that runs backwards means that the source was restarted.
  if (newBeats > std::numeric_limits<uint32_t>::max() / 2) newBeats = 0;
  hasBeatCount_ = true;
  lastBeatCount_ = features.beatCount;

  durationMs_ = addSaturated(durationMs_, elapsedMs);
  if (features.silence || newBeats == 0) return false;
  beats_ = addSaturated(beats_, newBeats);

  return config_.enabled && allowed && config_.beats > 0 && beats_ >= config_.beats &&
         durationMs_ >= std::max(config_.minDurationMs, kMinSceneDurationMs);
}

}  // namespace uniglow

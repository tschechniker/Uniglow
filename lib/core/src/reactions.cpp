// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/reactions.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

float TempoSpeedRule::target(const AudioFeatures& features) const {
  constexpr float kBaseSpeed = 1.0F;
  if (!config_.enabled || features.silence) return kBaseSpeed;
  // Written so that NaN also counts as uncertain.
  if (!(features.bpmConfidence >= config_.minConfidence)) return kBaseSpeed;
  if (!(features.bpm > 0.0F) || !(config_.referenceBpm > 0.0F)) return kBaseSpeed;
  const float factor = features.bpm / config_.referenceBpm;
  return std::isfinite(factor)
             ? std::max(config_.minFactor, std::min(factor, config_.maxFactor))
             : kBaseSpeed;
}

float TempoSpeedRule::update(const AudioFeatures& features, uint32_t elapsedMs) {
  const float goal = target(features);
  if (config_.smoothingMs == 0) {
    factor_ = goal;
  } else {
    const float step =
        1.0F - std::exp(-static_cast<float>(elapsedMs) / static_cast<float>(config_.smoothingMs));
    factor_ += (goal - factor_) * step;
  }
  return factor_;
}

}  // namespace uniglow

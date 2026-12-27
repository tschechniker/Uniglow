// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/audio.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr uint64_t kBeatLength = 60ULL * 1000 * 1000;  // one minute in ms * milliBpm

}  // namespace

void SimulatedFeatures::setBpm(float bpm) {
  if (!std::isfinite(bpm)) return;
  milliBpm_ = static_cast<uint32_t>(std::lround(std::clamp(bpm, 0.0F, kMaxBpm) * 1000.0F));
}

void SimulatedFeatures::setConfidence(float confidence) {
  if (!std::isfinite(confidence)) return;
  confidence_ = std::clamp(confidence, 0.0F, 1.0F);
}

void SimulatedFeatures::setLevel(float level) {
  if (std::isfinite(level)) level_ = std::clamp(level, 0.0F, 1.0F);
}

AudioFeatures SimulatedFeatures::update(uint32_t nowMs) {
  const uint32_t elapsedMs = started_ ? nowMs - lastMs_ : 0;  // correct across the overflow
  started_ = true;
  lastMs_ = nowMs;

  AudioFeatures features;
  if (!silence_ && level_ > 0.0F) {
    position_ += uint64_t{elapsedMs} * milliBpm_;
    beatCount_ += static_cast<uint32_t>(position_ / kBeatLength);
    position_ %= kBeatLength;

    // Every beat starts loud and fades until the next one.
    const float decay =
        milliBpm_ == 0 ? 0.0F
                       : 1.0F - static_cast<float>(position_) / static_cast<float>(kBeatLength);
    features.bass = level_ * decay * decay;
    features.mid = level_ * (0.3F + 0.3F * decay);
    features.treble = level_ * (0.2F + 0.2F * decay);
    features.level = (features.bass + features.mid + features.treble) / 3.0F;
    features.bpm = static_cast<float>(milliBpm_) / 1000.0F;
    features.bpmConfidence = milliBpm_ == 0 ? 0.0F : confidence_;
    features.beatPhase = static_cast<float>(position_) / static_cast<float>(kBeatLength);
    features.silence = false;
  }
  features.beatCount = beatCount_;
  return features;
}

}  // namespace uniglow

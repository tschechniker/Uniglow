// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/beat.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace uniglow {

namespace {

constexpr float kCorrectionMs = 300.0F;  // time constant
constexpr uint32_t kMaxStretch = 1024;

uint32_t findStretch(float bpm, uint32_t beatsPerStep, float maxStepsPerSecond) {
  // The clock may run faster than the music while it catches up.
  const float beatsPerSecond = bpm / 60.0F * (1.0F + BeatClock::kMaxCorrection);
  uint32_t stretch = 1;
  while (stretch < kMaxStretch &&
         beatsPerSecond / static_cast<float>(beatsPerStep * stretch) > maxStepsPerSecond) {
    stretch *= 2;
  }
  return stretch;
}

}  // namespace

void BeatClock::update(const AudioFeatures& features, uint32_t elapsedMs, float minConfidence,
                       float idleBpm) {
  // Written so that NaN also counts as uncertain.
  followsMusic_ = !features.silence && features.bpmConfidence >= minConfidence &&
                  features.bpm > 0.0F && std::isfinite(features.bpm);
  time_.bpm = followsMusic_ ? std::min(features.bpm, kMaxBpm) : idleBpm;
  if (!std::isfinite(time_.bpm) || time_.bpm < 0.0F) time_.bpm = 0.0F;

  double beats = static_cast<double>(elapsedMs) * static_cast<double>(time_.bpm) / 60000.0;
  if (followsMusic_ && std::isfinite(features.beatPhase)) {
    const uint64_t next = time_.position +
                          static_cast<uint64_t>(beats * static_cast<double>(BeatTime::kBeat));
    const float phase = static_cast<float>(next % BeatTime::kBeat) /
                        static_cast<float>(BeatTime::kBeat);
    float error = features.beatPhase - phase;
    error -= std::round(error);  // the shorter way, -0.5..0.5
    const float share = 1.0F - std::exp(-static_cast<float>(elapsedMs) / kCorrectionMs);
    const double limit = beats * static_cast<double>(kMaxCorrection);
    beats += std::clamp(static_cast<double>(error * share), -limit, limit);
  }
  time_.position += static_cast<uint64_t>(beats * static_cast<double>(BeatTime::kBeat));
}

void BeatCycle::start(const BeatTime& time) {
  *this = BeatCycle();
  stepStart_ = time.position - time.position % BeatTime::kBeat;
}

void BeatCycle::advance(const BeatTime& time, uint32_t beatsPerStep, uint32_t steps,
                        float maxStepsPerSecond) {
  if (beatsPerStep == 0 || steps == 0) return;
  if (stretch_ == 0) stretch_ = findStretch(time.bpm, beatsPerStep, maxStepsPerSecond);
  const uint64_t length = uint64_t{beatsPerStep} * stretch_ * BeatTime::kBeat;
  const uint64_t finished = (time.position - stepStart_) / length;
  if (finished > 0) {
    step_ = static_cast<uint32_t>((step_ + finished) % steps);
    stepStart_ += finished * length;
    stretch_ = findStretch(time.bpm, beatsPerStep, maxStepsPerSecond);
  }
  step_ %= steps;  // there may be fewer steps than before
  const uint64_t fraction = std::min<uint64_t>(
      (time.position - stepStart_) / (uint64_t{beatsPerStep} * stretch_),
      std::numeric_limits<uint32_t>::max());
  value_ = static_cast<uint32_t>((step_ * BeatTime::kBeat + fraction) / steps);
}

}  // namespace uniglow

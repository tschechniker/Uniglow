// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/audio.h"

#include <algorithm>
#include <cmath>

#include "uniglow/name.h"

namespace uniglow {

namespace {

constexpr uint64_t kBeatLength = 60ULL * 1000 * 1000;  // one minute in ms * milliBpm

// Removes a constant offset of the converter, but no audible bass.
constexpr float kDcFilterHz = 10.0F;
// The level is linear in decibels: 0 is this quiet, 1 is a full-scale sine.
constexpr float kLevelRangeDb = 50.0F;
constexpr float kFallPerSecond = 1.5F;  // so that people can read the level
// Silence starts late and ends at once, at a level clearly above its start.
constexpr float kSilenceSeconds = 2.0F;
constexpr float kSoundLevel = 0.08F;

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

// --- Analysis ---

AudioAnalysis::AudioAnalysis(uint32_t sampleRate)
    : sampleRate_(static_cast<float>(std::max<uint32_t>(sampleRate, 1000))),
      dcFilter_(1.0F - 2.0F * 3.14159265F * kDcFilterHz / sampleRate_) {}

void AudioAnalysis::reset() {
  started_ = false;
  quietSeconds_ = 0.0F;
  features_ = AudioFeatures();
}

const AudioFeatures& AudioAnalysis::process(const int16_t* samples, size_t count) {
  if (count == 0) return features_;
  if (!started_) {
    // Otherwise a constant offset would look like a loud click.
    lastInput_ = static_cast<float>(samples[0]) / 32768.0F;
    lastOutput_ = 0.0F;
    started_ = true;
  }
  float sum = 0.0F;
  for (size_t i = 0; i < count; ++i) {
    const float input = static_cast<float>(samples[i]) / 32768.0F;
    lastOutput_ = input - lastInput_ + dcFilter_ * lastOutput_;
    lastInput_ = input;
    sum += lastOutput_ * lastOutput_;
  }

  const float power = 2.0F * sum / static_cast<float>(count);  // 1 for a full-scale sine
  const float decibels = power > 1e-10F ? 10.0F * std::log10(power) : -100.0F;
  const float level = std::clamp(1.0F + decibels / kLevelRangeDb, 0.0F, 1.0F);
  const float seconds = static_cast<float>(count) / sampleRate_;
  features_.level = std::max(level, features_.level - kFallPerSecond * seconds);

  if (level > 0.0F) {
    quietSeconds_ = 0.0F;
  } else {
    quietSeconds_ = std::min(quietSeconds_ + seconds, kSilenceSeconds);
  }
  if (level >= kSoundLevel) features_.silence = false;
  if (quietSeconds_ >= kSilenceSeconds) features_.silence = true;
  return features_;
}

void FeatureLatch::write(const AudioFeatures& features) {
  const std::lock_guard<std::mutex> lock(mutex_);
  features_ = features;
}

void FeatureLatch::read(AudioFeatures& features) const {
  const std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  if (lock.owns_lock()) features = features_;
}

bool AudioText::set(std::string_view text) {
  if (text.empty() || text.size() > kMaxBytes || !isPrintableUtf8(text)) return false;
  text_[text.copy(text_.data(), kMaxBytes)] = '\0';
  return true;
}

}  // namespace uniglow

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

constexpr float kBassEndHz = 200.0F;
constexpr float kMidEndHz = 2000.0F;
// Music has less energy in higher bands, but all three should move alike.
constexpr std::array<float, 3> kBandGainDb = {0.0F, 3.0F, 9.0F};
constexpr float kBandRangeDb = 30.0F;  // a band this far below the reference is 0
constexpr float kBandFallPerSecond = 4.0F;  // still shows single beats
// The sensitivity follows a louder source quickly. For a quieter one, it is slow
// enough to keep the difference between loud and quiet passages.
constexpr float kReferenceRiseDb = 100.0F;  // per second
constexpr float kReferenceFallDb = 3.0F;
constexpr float kLowestReferenceDb = -36.0F;  // limits the amplification

constexpr float kLowestConfidence = 0.1F;

constexpr float kTau = 6.28318531F;

float toDecibels(float power) { return power > 1e-10F ? 10.0F * std::log10(power) : -100.0F; }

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
    features.energy = level_;
    features.silence = false;
  }
  features.beatCount = beatCount_;
  return features;
}

// --- Analysis ---

AudioAnalysis::AudioAnalysis(uint32_t sampleRate)
    : hopSeconds_(static_cast<float>(kHop) /
                  static_cast<float>(std::max<uint32_t>(sampleRate, 1000))),
      reference_(kLowestReferenceDb),
      tracker_(hopSeconds_),
      profile_(hopSeconds_),
      energy_(hopSeconds_) {
  const float rate = static_cast<float>(kHop) / hopSeconds_;
  dcFilter_ = 1.0F - kTau * kDcFilterHz / rate;
  const auto findBin = [rate](float hertz) {
    const float bin = std::ceil(hertz * static_cast<float>(Fft::kSize) / rate);
    return std::min(static_cast<size_t>(bin), Fft::kBins);
  };
  bassEnd_ = findBin(kBassEndHz);
  midEnd_ = findBin(kMidEndHz);
  // A Hann window, so that one tone does not appear in all bands.
  for (size_t i = 0; i < window_.size(); ++i) {
    const float turn = static_cast<float>(i) / static_cast<float>(window_.size());
    window_[i] = 0.5F - 0.5F * std::cos(kTau * turn);
  }
}

void AudioAnalysis::reset() {
  started_ = false;
  quietSeconds_ = 0.0F;
  history_.fill(0.0F);
  filled_ = 0;
  reference_ = kLowestReferenceDb;
  tracker_.reset();
  profile_.reset();
  energy_.reset();
  const uint32_t beatCount = features_.beatCount;
  features_ = AudioFeatures();
  features_.beatCount = beatCount;
}

const AudioFeatures& AudioAnalysis::process(const int16_t* samples, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    const float input = static_cast<float>(samples[i]) / 32768.0F;
    if (!started_) {
      // Otherwise a constant offset would look like a loud click.
      lastInput_ = input;
      lastOutput_ = 0.0F;
      started_ = true;
    }
    lastOutput_ = input - lastInput_ + dcFilter_ * lastOutput_;
    lastInput_ = input;
    history_[kHop + filled_++] = lastOutput_;
    if (filled_ == kHop) finishHop();
  }
  return features_;
}

void AudioAnalysis::finishHop() {
  float sum = 0.0F;
  for (size_t i = kHop; i < history_.size(); ++i) sum += history_[i] * history_[i];
  const float decibels = toDecibels(2.0F * sum / static_cast<float>(kHop));
  const float level = std::clamp(1.0F + decibels / kLevelRangeDb, 0.0F, 1.0F);
  features_.level = std::max(level, features_.level - kFallPerSecond * hopSeconds_);

  if (level > 0.0F) {
    quietSeconds_ = 0.0F;
  } else {
    quietSeconds_ = std::min(quietSeconds_ + hopSeconds_, kSilenceSeconds);
  }
  if (level >= kSoundLevel) features_.silence = false;
  if (quietSeconds_ >= kSilenceSeconds) features_.silence = true;

  if (!features_.silence) {
    for (size_t i = 0; i < windowed_.size(); ++i) windowed_[i] = history_[i] * window_[i];
    fft_.transform(windowed_, spectrum_);
  }
  updateBands(features_.silence || level <= 0.0F);
  updateBeat();
  updateSound(level <= 0.0F);
  updateEnergy(level <= 0.0F);
  std::copy(history_.begin() + kHop, history_.end(), history_.begin());
  filled_ = 0;
}

void AudioAnalysis::updateBands(bool isQuiet) {
  std::array<float, 3> bands{};
  // In silence the sensitivity stays as it is. Otherwise it would rise until
  // the noise of the input looks like music.
  if (!isQuiet) {
    std::array<float, 3> sums{};
    for (size_t k = 1; k < Fft::kBins; ++k) {
      const float power = spectrum_[k].re * spectrum_[k].re + spectrum_[k].im * spectrum_[k].im;
      sums[k < bassEnd_ ? 0 : k < midEnd_ ? 1 : 2] += power;
    }
    // A full-scale sine is 1. It spreads over several frequencies, whose sum
    // depends on the window.
    constexpr auto kSize = static_cast<float>(Fft::kSize);
    constexpr float kScale = 1.0F / (kSize * kSize * 0.09375F);
    float loudest = -100.0F;
    for (size_t i = 0; i < bands.size(); ++i) {
      bands[i] = toDecibels(sums[i] * kScale) + kBandGainDb[i];
      loudest = std::max(loudest, bands[i]);
    }
    reference_ = std::clamp(loudest, reference_ - kReferenceFallDb * hopSeconds_,
                            reference_ + kReferenceRiseDb * hopSeconds_);
    reference_ = std::max(reference_, kLowestReferenceDb);
    for (float& band : bands) {
      band = std::clamp(1.0F + (band - reference_) / kBandRangeDb, 0.0F, 1.0F);
    }
  }
  const float fall = kBandFallPerSecond * hopSeconds_;
  features_.bass = std::max(bands[0], features_.bass - fall);
  features_.mid = std::max(bands[1], features_.mid - fall);
  features_.treble = std::max(bands[2], features_.treble - fall);
  if (features_.silence) features_.bass = features_.mid = features_.treble = 0.0F;
}

// Sounds without any regularity have no tempo at all. For everything else, the
// reaction rules decide which confidence they need.
void AudioAnalysis::updateBeat() {
  if (features_.silence) {
    // The next song has nothing to do with the last one.
    if (tracker_.hops() > 0) tracker_.reset();
    features_.bpm = features_.bpmConfidence = features_.beatPhase = 0.0F;
    return;
  }
  tracker_.process(spectrum_, fft_);
  features_.bpmConfidence = tracker_.confidence();
  const bool hasTempo = features_.bpmConfidence >= kLowestConfidence;
  features_.bpm = hasTempo ? tracker_.bpm() : 0.0F;
  features_.beatPhase = hasTempo ? tracker_.phase() : 0.0F;
  if (hasTempo && tracker_.isBeat()) ++features_.beatCount;
}

// Short pauses do not belong to the sound of the music.
void AudioAnalysis::updateSound(bool isQuiet) {
  if (features_.silence) {
    profile_.reset();
  } else if (!isQuiet) {
    profile_.process(spectrum_);
  }
  features_.soundChange = profile_.change();
}

void AudioAnalysis::updateEnergy(bool isQuiet) {
  if (features_.silence) {
    energy_.reset();
  } else if (!isQuiet) {
    energy_.process(spectrum_);
  }
  features_.energy = energy_.value();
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

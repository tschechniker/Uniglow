// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/energy.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr float kLowestHz = 40.0F;
constexpr float kHighestHz = 14000.0F;
constexpr float kBassEndHz = 150.0F;
constexpr float kFloor = 1e-4F;  // compared to all frequencies together
constexpr float kNothing = 1e-6F;

// Time constants in seconds.
constexpr float kLoudnessSeconds = 2.0F;
constexpr float kAverageSeconds = 4.0F;
constexpr float kReferenceRiseSeconds = 4.0F;
constexpr float kLongestSeconds = 100.0F;
constexpr float kLeastSeconds = 1.0F;  // before the first result

// Fitted to 101 real songs. On average, nine out of ten lively ones are above a
// third, and three out of four calm ones below. No calm one is above two thirds.
constexpr float kPerOnset = 0.80F;
constexpr float kPerBassDb = 0.038F;
constexpr float kOffset = -0.42F;
constexpr float kFullBassDb = -4.0F;  // compared to everything, more does not count
constexpr float kPerQuietDb = 0.03F;
constexpr float kMostQuietDb = 15.0F;
constexpr float kReferenceFallDb = 0.05F;  // per second

float toDecibels(float power) { return 10.0F * std::log10(power); }

}  // namespace

EnergyMeter::EnergyMeter(float hopSeconds) : hopSeconds_(hopSeconds) {
  const float rate = static_cast<float>(Fft::kSize) / 2.0F / hopSeconds;
  const auto findBin = [rate](float hertz) {
    const float bin = std::ceil(hertz * static_cast<float>(Fft::kSize) / rate);
    return static_cast<uint16_t>(std::clamp(bin, 1.0F, static_cast<float>(Fft::kBins)));
  };
  edges_[0] = findBin(kLowestHz);
  for (size_t step = 1; step <= kBands; ++step) {
    const float share = static_cast<float>(step) / static_cast<float>(kBands);
    // Some of the lowest bands contain no frequency.
    const uint16_t end = findBin(kLowestHz * std::pow(kHighestHz / kLowestHz, share));
    if (end > edges_[bandCount_]) edges_[++bandCount_] = end;
  }
  bassEnd_ = findBin(kBassEndHz);
}

void EnergyMeter::reset() {
  last_ = {};
  hasReference_ = false;
  seconds_ = 0.0F;
  loudness_ = onsets_ = power_ = bass_ = reference_ = value_ = 0.0F;
}

// How much the latest value counts. Averages of all values so far at first.
float EnergyMeter::share(float seconds) const {
  return hopSeconds_ / std::min(seconds, std::max(seconds_, hopSeconds_));
}

void EnergyMeter::process(const Fft::Spectrum& spectrum) {
  std::array<float, kBands> bands{};
  float total = 0.0F;
  float bass = 0.0F;
  for (size_t band = 0; band < bandCount_; ++band) {
    for (size_t k = edges_[band]; k < edges_[band + 1]; ++k) {
      const float power = spectrum[k].re * spectrum[k].re + spectrum[k].im * spectrum[k].im;
      bands[band] += power;
      if (k < bassEnd_) bass += power;
    }
    total += bands[band];
  }
  // Written so that NaN also counts as nothing.
  if (!(total > kNothing && std::isfinite(total)) || bandCount_ == 0) return;

  const bool isFirst = seconds_ <= 0.0F;
  seconds_ = std::min(seconds_ + hopSeconds_, kLongestSeconds);
  loudness_ += (total - loudness_) * share(kLoudnessSeconds);

  float onset = 0.0F;
  for (size_t band = 0; band < bandCount_; ++band) {
    const float decibels = toDecibels(bands[band] / loudness_ + kFloor);
    if (!isFirst) onset += std::max(decibels - last_[band], 0.0F);
    last_[band] = decibels;
  }
  const float average = share(kAverageSeconds);
  onsets_ += (onset / static_cast<float>(bandCount_) - onsets_) * average;
  power_ += (total - power_) * average;
  bass_ += (bass - bass_) * average;
  if (seconds_ < kLeastSeconds) return;

  const float decibels = toDecibels(power_);
  if (!hasReference_) reference_ = decibels;
  hasReference_ = true;
  if (decibels > reference_) {
    reference_ += (decibels - reference_) * share(kReferenceRiseSeconds);
  } else {
    reference_ = std::max(reference_ - kReferenceFallDb * hopSeconds_, decibels);
  }
  const float quiet = std::min(reference_ - decibels, kMostQuietDb);
  const float bassShare = std::min(toDecibels(bass_ / power_ + kFloor), kFullBassDb);
  value_ = std::clamp(
      kOffset + kPerOnset * onsets_ + kPerBassDb * bassShare - kPerQuietDb * quiet, 0.0F, 1.0F);
}

}  // namespace uniglow

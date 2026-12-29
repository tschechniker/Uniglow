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
constexpr float kLoudest = 8.0F;  // compared to the average, a louder bang does not count more

// Time constants in seconds.
constexpr float kLoudnessSeconds = 2.0F;
constexpr float kAverageSeconds = 4.0F;
constexpr float kUsualSeconds = 300.0F;
constexpr float kLeastSeconds = 1.0F;       // before the first result
constexpr float kComparableSeconds = 40.0F;  // until differences fully count

// The kind of music on a fixed scale. Fitted to 101 real songs, so that most calm
// ones are below a third and most lively ones above.
constexpr float kKindPerOnset = 0.80F;
constexpr float kKindPerBassDb = 0.038F;
constexpr float kKindOffset = -0.42F;
constexpr float kFullBassDb = -4.0F;  // compared to everything, more does not count

// What drives the music within a song. Fitted to the dynamics of the same songs,
// after a level control had removed them.
constexpr float kDrivePerOnset = 1.3F;
constexpr float kDrivePerBassDb = 0.4F;
constexpr float kLeastDeviation = 0.5F;  // of music that never changes
constexpr float kMostDeviations = 2.5F;

// How both add up. Differences count less in calm music.
constexpr float kPerKind = 0.55F;
constexpr float kPerDeviation = 0.12F;
constexpr float kPerDeviationAndKind = 0.45F;
constexpr float kLivelyKind = 0.4F;

float toDecibels(float power) { return 10.0F * std::log10(power); }

// How much the latest value counts. Averages of all values so far at first.
float share(float elapsedSeconds, float averageSeconds, float secondsSoFar) {
  return elapsedSeconds / std::min(averageSeconds, std::max(secondsSoFar, elapsedSeconds));
}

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
  pause();
  usualSeconds_ = usualKind_ = usualDrive_ = variance_ = 0.0F;
}

void EnergyMeter::pause() {
  last_ = {};
  seconds_ = loudness_ = onsets_ = power_ = bass_ = value_ = 0.0F;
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
  seconds_ = std::min(seconds_ + hopSeconds_, kAverageSeconds);
  if (!isFirst) {
    const float limit = std::min(kLoudest * power_ / total, 1.0F);
    total *= limit;
    bass *= limit;
    for (float& band : bands) band *= limit;
  }
  loudness_ += (total - loudness_) * share(hopSeconds_, kLoudnessSeconds, seconds_);

  float onset = 0.0F;
  for (size_t band = 0; band < bandCount_; ++band) {
    const float decibels = toDecibels(bands[band] / loudness_ + kFloor);
    if (!isFirst) onset += std::max(decibels - last_[band], 0.0F);
    last_[band] = decibels;
  }
  const float average = share(hopSeconds_, kAverageSeconds, seconds_);
  onsets_ += (onset / static_cast<float>(bandCount_) - onsets_) * average;
  power_ += (total - power_) * average;
  bass_ += (bass - bass_) * average;
  if (seconds_ >= kLeastSeconds) compare(hopSeconds_);
}

void EnergyMeter::compare(float elapsedSeconds) {
  const float bass = toDecibels(bass_ / power_ + kFloor);
  const float kind = std::clamp(kKindOffset + kKindPerOnset * onsets_ +
                                    kKindPerBassDb * std::min(bass, kFullBassDb),
                                0.0F, 1.0F);
  const float drive = kDrivePerOnset * onsets_ + kDrivePerBassDb * bass;

  usualSeconds_ = std::min(usualSeconds_ + elapsedSeconds, kUsualSeconds);
  const float latest = share(elapsedSeconds, kUsualSeconds, usualSeconds_);
  const float difference = drive - usualDrive_;
  usualKind_ += (kind - usualKind_) * latest;
  usualDrive_ += difference * latest;
  variance_ = (1.0F - latest) * (variance_ + latest * difference * difference);

  const float deviations = std::clamp(
      (drive - usualDrive_) / std::max(std::sqrt(variance_), kLeastDeviation), -kMostDeviations,
      kMostDeviations);
  const float effect =
      (kPerDeviation + kPerDeviationAndKind * std::min(usualKind_, kLivelyKind)) *
      std::min(usualSeconds_ / kComparableSeconds, 1.0F);
  value_ = std::clamp(0.5F + kPerKind * (usualKind_ - 0.5F) + effect * deviations, 0.0F, 1.0F);
}

}  // namespace uniglow

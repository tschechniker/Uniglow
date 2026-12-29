// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/sound_profile.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr float kLowestHz = 40.0F;
constexpr float kHighestHz = 14000.0F;
constexpr float kStepsPerRange = 36.0F;  // some of the lowest ones contain no frequency
constexpr float kFloor = 1e-6F;          // compared to all bands together
constexpr float kLeastDeviation = 1.0F;  // in decibels, of music that never changes
constexpr size_t kLeastPast = 8;         // blocks
// The difference that stands for 1. Half of it, the default in AutomationConfig,
// is in the middle of the range that worked best in mixes of 76 real songs.
constexpr float kFullChange = 3.1F;

}  // namespace

SoundProfile::SoundProfile(float hopSeconds)
    : hopsPerSecond_(static_cast<uint32_t>(std::max(1.0F, std::round(1.0F / hopSeconds)))) {
  const float rate = static_cast<float>(Fft::kSize) / 2.0F / hopSeconds;
  const auto findBin = [rate](float step) {
    const float hertz = kLowestHz * std::pow(kHighestHz / kLowestHz, step / kStepsPerRange);
    const float bin = std::ceil(hertz * static_cast<float>(Fft::kSize) / rate);
    return static_cast<uint16_t>(std::clamp(bin, 1.0F, static_cast<float>(Fft::kBins)));
  };
  edges_[0] = findBin(0.0F);
  for (float step = 1.0F; step <= kStepsPerRange && bandCount_ < kBands; ++step) {
    const uint16_t end = findBin(step);
    if (end > edges_[bandCount_]) edges_[++bandCount_] = end;
  }
}

void SoundProfile::reset() {
  power_ = sum_ = {};
  hops_ = seconds_ = 0;
  next_ = count_ = 0;
  change_ = 0.0F;
}

void SoundProfile::process(const Fft::Spectrum& spectrum) {
  for (size_t band = 0; band < bandCount_; ++band) {
    float sum = 0.0F;
    for (size_t k = edges_[band]; k < edges_[band + 1]; ++k) {
      sum += spectrum[k].re * spectrum[k].re + spectrum[k].im * spectrum[k].im;
    }
    power_[band] += sum / static_cast<float>(edges_[band + 1] - edges_[band]);
  }
  if (++hops_ >= hopsPerSecond_) finishSecond();
}

void SoundProfile::finishSecond() {
  hops_ = 0;
  float total = 0.0F;
  for (const float power : power_) total += power;
  // Written so that NaN also counts as nothing.
  if (!(total > 1e-6F && std::isfinite(total))) {
    power_ = {};
    return;
  }
  for (size_t band = 0; band < bandCount_; ++band) {
    sum_[band] += 10.0F * std::log10(power_[band] / total + kFloor);
  }
  power_ = {};
  if (++seconds_ < kSecondsPerBlock) return;

  float mean = 0.0F;
  for (const float sum : sum_) mean += sum;
  mean /= static_cast<float>(bandCount_);
  for (size_t band = 0; band < bandCount_; ++band) {
    blocks_[next_][band] = (sum_[band] - mean) / static_cast<float>(kSecondsPerBlock);
  }
  sum_ = {};
  seconds_ = 0;
  next_ = (next_ + 1) % kBlocks;
  count_ = std::min(count_ + 1, kBlocks);
  compare();
}

SoundProfile::Block SoundProfile::average(size_t age) const {
  Block result{};
  for (size_t i = 0; i < kRecent; ++i) {
    for (size_t band = 0; band < bandCount_; ++band) result[band] += block(age + i)[band];
  }
  for (float& value : result) value /= static_cast<float>(kRecent);
  return result;
}

// Bands that change a lot within the music count less.
void SoundProfile::compare() {
  constexpr size_t kFirstPast = kRecent + kGap;
  if (count_ < kFirstPast + kLeastPast) return;
  const auto pastCount = static_cast<float>(count_ - kFirstPast);
  Block weights{};
  for (size_t band = 0; band < bandCount_; ++band) {
    float mean = 0.0F;
    for (size_t age = kFirstPast; age < count_; ++age) mean += block(age)[band];
    mean /= pastCount;
    float variance = 0.0F;
    for (size_t age = kFirstPast; age < count_; ++age) {
      const float deviation = block(age)[band] - mean;
      variance += deviation * deviation;
    }
    weights[band] = 1.0F / (variance / pastCount / 2.0F + kLeastDeviation * kLeastDeviation);
  }

  const Block recent = average(0);
  float smallest = -1.0F;
  for (size_t age = kFirstPast; age + kRecent <= count_; ++age) {
    const Block past = average(age);
    float distance = 0.0F;
    for (size_t band = 0; band < bandCount_; ++band) {
      const float difference = recent[band] - past[band];
      distance += difference * difference * weights[band];
    }
    if (smallest < 0.0F || distance < smallest) smallest = distance;
  }
  const float change = std::sqrt(smallest / static_cast<float>(bandCount_)) / kFullChange;
  change_ = std::min(change, 1.0F);
}

}  // namespace uniglow

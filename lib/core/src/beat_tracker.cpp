// SPDX-License-Identifier: GPL-3.0-or-later
// Based on BTrack 1.0.7, a real-time beat tracker by Adam Stark, Matthew Davies
// and Mark Plumbley, https://github.com/adamstark/BTrack
// Copyright (C) 2008-2014 Queen Mary University of London
//
// This program is free software: you can redistribute it and/or modify it under
// the terms of the GNU General Public License as published by the Free Software
// Foundation, either version 3 of the License, or (at your option) any later
// version. It is distributed WITHOUT ANY WARRANTY, see the file LICENSE.
//
// Changed for Uniglow in December 2026, see beat_tracker.h.
//
// The equations are explained in: A. M. Stark, Musicians and Machines: Bridging
// the Semantic Gap in Live Performance, chapter 3, PhD thesis, 2011.
#include "uniglow/beat_tracker.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace uniglow {

namespace {

constexpr float kSlowestBpm = 80.0F;
constexpr float kBpmStep = 2.0F;
constexpr float kPreferredBpm = 120.0F;
constexpr float kTightness = 5.0F;  // how strictly beats keep their distance
constexpr float kMomentum = 0.9F;   // of the score, compared to a new onset
constexpr float kTempoDeviation = 5.0F;  // in steps, from one beat to the next

// Our own additions.
constexpr float kRecentSeconds = 4.0F;
constexpr float kLeastSeconds = 2.5F;  // of music before the first result
constexpr float kCheckSeconds = 0.4F;  // between two looks at the recent onsets
constexpr float kSameTempo = 0.04F;    // largest difference
constexpr float kClear = 0.25F;        // similarity that a new song needs
constexpr float kMargin = 0.1F;        // by which it has to beat the current tempo
constexpr float kEvidence = 0.8F;      // the sum of what goes beyond, to believe it
constexpr float kUnrelated = 0.3F;     // similarity of noise after one beat
constexpr float kRegular = 0.6F;       // similarity of music with a clear beat
constexpr float kWeak = 0.005F;  // deviation of the onsets, compared to the loudness
constexpr float kStrong = 0.015F;
constexpr float kLoudnessSeconds = 2.0F;
constexpr float kConfidenceShare = 0.35F;  // of a new result
constexpr float kMaxDeviation = 0.2F;      // of a beat that belongs to the same tempo

// Keeps only what stands out from the values around it.
template <size_t N>
void removeAverage(std::array<float, N>& values, float* thresholds) {
  constexpr size_t kAfter = 7;
  constexpr size_t kBefore = 8;
  const auto mean = [&](size_t start, size_t end) {
    const float sum = std::accumulate(values.begin() + static_cast<std::ptrdiff_t>(start),
                                      values.begin() + static_cast<std::ptrdiff_t>(end), 0.0F);
    return sum / static_cast<float>(end - start);
  };
  for (size_t i = 0; i < N; ++i) {
    if (i <= kAfter) {
      thresholds[i] = mean(1, i + kBefore);
    } else if (i < N - kAfter) {
      thresholds[i] = mean(i - kBefore, i + kAfter);
    } else {
      thresholds[i] = mean(i - kAfter, N);
    }
  }
  for (size_t i = 0; i < N; ++i) values[i] = std::max(values[i] - thresholds[i], 0.0F);
}

}  // namespace

BeatTracker::BeatTracker(float hopSeconds)
    : hopSeconds_(std::clamp(hopSeconds, 0.006F, 0.033F)), lagAtOneBpm_(60.0F / hopSeconds_) {
  const float preferredLag = lagAtOneBpm_ / kPreferredBpm;
  for (size_t i = 0; i < lagWeights_.size(); ++i) {
    const float share = static_cast<float>(i) / preferredLag;
    lagWeights_[i] = share / preferredLag * std::exp(-share * share / 2.0F);
  }
  for (size_t i = 0; i < transitions_.size(); ++i) {
    const float distance = static_cast<float>(i) / kTempoDeviation;
    transitions_[i] = std::exp(-distance * distance / 2.0F);
  }
  const auto hopsIn = [this](float seconds) {
    return static_cast<uint32_t>(std::lround(seconds / hopSeconds_));
  };
  recentHops_ = std::min<uint32_t>(hopsIn(kRecentSeconds), kHistory);
  leastHops_ = hopsIn(kLeastSeconds);
  checkHops_ = hopsIn(kCheckSeconds);
  reset();
}

void BeatTracker::reset() {
  bins_.fill({});
  scores_.fill(0.0F);
  tempos_.fill(1.0F);
  setPeriod(static_cast<size_t>(std::lround(lagAtOneBpm_ / kPreferredBpm)));
  // Assumes the preferred tempo at first.
  for (size_t i = 0; i < onsets_.size(); ++i) onsets_[i] = i % period_ == 0 ? 1.0F : 0.0F;
  toPrediction_ = 10;
  toBeat_ = -1;
  isBeat_ = false;
  hops_ = 0;
  songHops_ = 0;
  beatCount_ = 0;
  evidence_ = 0.0F;
  loudness_ = 0.0F;
  confidence_ = 0.0F;
}

void BeatTracker::process(const Fft::Spectrum& spectrum, Fft& fft) {
  // The tiny constant avoids a score of zero.
  addToHistory(measureOnset(spectrum) + 0.0001F);
  ++hops_;
  songHops_ = std::min<uint32_t>(songHops_ + 1, kHistory);
  --toPrediction_;
  --toBeat_;
  if (hops_ >= leastHops_ && hops_ % checkHops_ == 0) {
    prepareLast(std::min(songHops_, recentHops_));
    findNewSong();
    prepareLast(songHops_);
    measureConfidence();
  }
  if (toPrediction_ == 0) predictBeat();  // halfway between two beats
  isBeat_ = toBeat_ == 0;
  if (!isBeat_) return;
  rememberBeat();
  estimateTempo(fft);
}

// The complex spectral difference: how much the sound differs from what its
// frequencies would do on their own. Only counts what becomes louder.
float BeatTracker::measureOnset(const Fft::Spectrum& spectrum) {
  float sum = 0.0F;
  float total = 0.0F;
  for (size_t i = 0; i < bins_.size(); ++i) {
    Bin& bin = bins_[i];
    const Complex value = spectrum[i];
    const float magnitude = std::sqrt(value.re * value.re + value.im * value.im);
    const Complex phase = magnitude > 0.0F
                              ? Complex{value.re / magnitude, value.im / magnitude}
                              : Complex{1.0F, 0.0F};
    if (magnitude > bin.magnitude) {
      // The cosine of phase - 2 * last + beforeLast.
      const Complex a = phase * conjugate(bin.last);
      const Complex b = bin.last * conjugate(bin.beforeLast);
      const float cosine = (a * conjugate(b)).re;
      const float square = magnitude * magnitude + bin.magnitude * bin.magnitude -
                           2.0F * magnitude * bin.magnitude * cosine;
      // All others also exist as negative frequencies.
      sum += std::sqrt(std::max(square, 0.0F)) * (i == 0 ? 1.0F : 2.0F);
    }
    bin = {magnitude, phase, bin.last};
    total += 2.0F * magnitude;
  }
  loudness_ += (total - loudness_) * std::min(hopSeconds_ / kLoudnessSeconds, 1.0F);
  return sum;
}

// The score of a hop is high if it has an onset and if the score was high one
// beat before.
void BeatTracker::addScore(float onset) {
  const float score = (1.0F - kMomentum) * onset + kMomentum * bestPastScore(scores_.data());
  std::copy(scores_.begin() + 1, scores_.end(), scores_.begin());
  scores_.back() = score;
}

void BeatTracker::addToHistory(float onset) {
  addScore(onset);
  std::copy(onsets_.begin() + 1, onsets_.end(), onsets_.begin());
  onsets_.back() = onset;
}

void BeatTracker::setPeriod(size_t period) {
  period = std::clamp<size_t>(period, 8, kMaxPeriod);
  if (period == period_) return;
  period_ = period;
  // From two beats to half a beat ago, the highest value is one beat ago.
  const auto length = static_cast<float>(period);
  for (size_t i = 0; i <= 2 * period - (period + 1) / 2; ++i) {
    const float distance = 2.0F - static_cast<float>(i) / length;
    const float exponent = kTightness * std::log(distance);
    pastWeights_[i] = std::exp(-exponent * exponent / 2.0F);
  }
}

// The array has kHistory values, of which the last one is the latest.
float BeatTracker::bestPastScore(const float* score) const {
  const size_t start = kHistory - 2 * period_;
  const size_t end = kHistory - (period_ + 1) / 2;
  float best = 0.0F;
  for (size_t i = start; i <= end; ++i) {
    best = std::max(best, score[i] * pastWeights_[i - start]);
  }
  return best;
}

// Continues the score into the future, as if there were no more onsets, and
// chooses the best hop there.
void BeatTracker::predictBeat() {
  std::copy(scores_.begin(), scores_.end(), future_.begin());
  const float half = static_cast<float>(period_) / 2.0F;
  float best = 0.0F;
  for (size_t i = 0; i < period_; ++i) {
    const float score = bestPastScore(future_.data() + i);
    future_[kHistory + i] = score;
    const float distance = (static_cast<float>(i + 1) - half) / half;
    const float expected = score * std::exp(-distance * distance / 2.0F);
    if (expected > best) {
      best = expected;
      toBeat_ = static_cast<int>(i);
    }
  }
  toPrediction_ = toBeat_ + static_cast<int>((period_ + 1) / 2);
}

// Afterwards, work_ says how similar the onsets are to themselves some hops
// later.
void BeatTracker::correlate(Fft& fft) {
  padded_.fill(0.0F);
  std::copy(work_.begin(), work_.end(), padded_.begin());
  fft.transform(padded_, spectrum_);
  // The transform of the powers is the correlation. They are symmetric.
  for (size_t i = 0; i < spectrum_.size(); ++i) {
    const float power = spectrum_[i].re * spectrum_[i].re + spectrum_[i].im * spectrum_[i].im;
    padded_[i] = power;
    if (i > 0) padded_[Fft::kSize - i] = power;
  }
  fft.transform(padded_, spectrum_);
  for (size_t i = 0; i < work_.size(); ++i) {
    // Long distances have fewer pairs of values.
    work_[i] = std::abs(spectrum_[i].re) / static_cast<float>(kHistory - i);
  }
}

void BeatTracker::estimateTempo(Fft& fft) {
  work_ = onsets_;
  removeAverage(work_, future_.data());
  correlate(fft);

  // A tempo is likely if there is something after one, two, three and four
  // beats.
  std::array<float, kLags> lags{};
  for (size_t lag = 2; lag < kLags; ++lag) {
    for (size_t beats = 1; beats <= 4; ++beats) {
      float sum = 0.0F;
      for (size_t i = beats * lag - (beats - 1); i <= beats * lag + (beats - 1); ++i) {
        sum += work_[i - 1];
      }
      lags[lag - 1] += sum * lagWeights_[lag - 1] / static_cast<float>(2 * beats - 1);
    }
  }
  removeAverage(lags, future_.data());

  // The tempo rarely changes much from one beat to the next.
  std::array<float, kTempos> next{};
  float sum = 0.0F;
  for (size_t i = 0; i < kTempos; ++i) {
    const float bpm = kSlowestBpm + kBpmStep * static_cast<float>(i);
    const auto valueAt = [&](float tempo) {
      const auto lag = static_cast<size_t>(std::lround(lagAtOneBpm_ / tempo));
      return lags[std::clamp<size_t>(lag, 1, kLags) - 1];
    };
    float before = 0.0F;
    for (size_t k = 0; k < kTempos; ++k) {
      before = std::max(before, tempos_[k] * transitions_[i > k ? i - k : k - i]);
    }
    next[i] = before * (valueAt(bpm) + valueAt(2.0F * bpm));
    sum += next[i];
  }
  // Without any onsets, the tempo stays.
  if (!(sum > 0.0F)) return;
  for (size_t i = 0; i < kTempos; ++i) tempos_[i] = next[i] / sum;
  const auto best = std::max_element(tempos_.begin(), tempos_.end()) - tempos_.begin();
  const float bpm = kSlowestBpm + kBpmStep * static_cast<float>(best);
  setPeriod(static_cast<size_t>(std::lround(lagAtOneBpm_ / bpm)));
}

// --- Not part of BTrack ---

void BeatTracker::rememberBeat() {
  if (beatCount_ > 0) {
    const auto distance = static_cast<float>(hops_ - beats_[0]);
    const float expected = lagAtOneBpm_ / bpm();
    if (std::abs(distance - expected) > kMaxDeviation * expected) beatCount_ = 0;
  }
  std::copy_backward(beats_.begin(), beats_.end() - 1, beats_.end());
  beats_[0] = hops_;
  beatCount_ = std::min(beatCount_ + 1, beats_.size());
}

// BTrack only knows tempos that are whole numbers of hops. The distance of
// several beats is more precise.
float BeatTracker::bpm() const {
  constexpr size_t kEnough = 4;
  if (beatCount_ < kEnough) return lagAtOneBpm_ / static_cast<float>(period_);
  const uint32_t distance = beats_[0] - beats_[beatCount_ - 1];
  return lagAtOneBpm_ * static_cast<float>(beatCount_ - 1) / static_cast<float>(distance);
}

float BeatTracker::phase() const {
  if (beatCount_ == 0) return 0.0F;
  const float beats = static_cast<float>(hops_ - beats_[0]) * bpm() / lagAtOneBpm_;
  return std::min(beats, 0.999F);
}

// Prepares the last onsets for similarity().
void BeatTracker::prepareLast(size_t hops) {
  recentStart_ = kHistory - hops;
  const auto start = static_cast<std::ptrdiff_t>(recentStart_);
  std::fill(work_.begin(), work_.begin() + start, 0.0F);
  std::copy(onsets_.begin() + start, onsets_.end(), work_.begin() + start);
  removeAverage(work_, future_.data());
  // Blurred, because a beat rarely lasts for a whole number of hops.
  float mean = 0.0F;
  float before = 0.0F;
  for (size_t i = recentStart_; i < kHistory; ++i) {
    const float after = i + 1 < kHistory ? work_[i + 1] : 0.0F;
    const float blurred = (before + 2.0F * work_[i] + after) / 4.0F;
    before = work_[i];
    work_[i] = blurred;
    mean += blurred;
  }
  const auto count = static_cast<float>(kHistory - recentStart_);
  mean /= count;
  variance_ = 0.0F;
  for (size_t i = recentStart_; i < kHistory; ++i) {
    work_[i] -= mean;
    variance_ += work_[i] * work_[i];
  }
  variance_ /= count;
}

// How much the recent onsets repeat after some hops: 1 completely, 0 not at all.
// Returns false if the time is too short to tell.
bool BeatTracker::similarity(float hops, float& result) const {
  const auto lag = static_cast<size_t>(std::lround(hops));
  const size_t count = kHistory - recentStart_;
  if (lag > count / 2) return false;
  float sum = 0.0F;
  for (size_t i = recentStart_; i + lag < kHistory; ++i) sum += work_[i] * work_[i + lag];
  result = variance_ > 0.0F ? sum / static_cast<float>(count - lag) / variance_ : 0.0F;
  return true;
}

// How clearly the recent onsets stand out from the sound, from 0 to 1.
float BeatTracker::strength() const {
  if (!(loudness_ > 0.0F)) return 0.0F;
  const float share = std::sqrt(variance_) / loudness_;
  return std::clamp((share - kWeak) / (kStrong - kWeak), 0.0F, 1.0F);
}

// How well a tempo explains the recent onsets.
float BeatTracker::rate(float bpm) const {
  float sum = 0.0F;
  float count = 0.0F;
  for (const float beats : {1.0F, 2.0F, 3.0F, 4.0F}) {
    float value = 0.0F;
    if (!similarity(beats * lagAtOneBpm_ / bpm, value)) break;
    sum += value;
    count += 1.0F;
  }
  return count > 0.0F ? sum / count : 0.0F;
}

// BTrack changes its tempo in small steps, which makes it reliable within a song
// but slow after a change. This looks only at the last seconds, without any
// memory. If another tempo fits much better, BTrack starts there soon. If it fits
// only a little better, this needs several looks with the same result.
void BeatTracker::findNewSong() {
  float best = 0.0F;
  float bestBpm = 0.0F;
  for (size_t i = 0; i <= 2 * (kTempos - 1); ++i) {
    const float bpm = kSlowestBpm + kBpmStep / 2.0F * static_cast<float>(i);
    const float value = rate(bpm);
    if (value <= best) continue;
    best = value;
    bestBpm = bpm;
  }
  const float current = this->bpm();
  const bool isOther = std::abs(bestBpm - current) > kSameTempo * current;
  const float better = best - std::max(rate(current), 0.0F) - kMargin;
  if (!isOther || best < kClear || better <= 0.0F) {
    evidence_ = 0.0F;
    return;
  }
  if (std::abs(bestBpm - candidate_) > kSameTempo * bestBpm) evidence_ = 0.0F;
  candidate_ = bestBpm;
  evidence_ += better * strength();
  if (evidence_ >= kEvidence) startAt(bestBpm);
}

void BeatTracker::startAt(float bpm) {
  evidence_ = 0.0F;
  songHops_ = static_cast<uint32_t>(kHistory - recentStart_);
  beatCount_ = 0;
  for (size_t i = 0; i < kTempos; ++i) {
    const float steps = (kSlowestBpm + kBpmStep * static_cast<float>(i) - bpm) / kBpmStep;
    tempos_[i] = std::exp(-steps * steps / 2.0F);
  }
  setPeriod(static_cast<size_t>(std::lround(lagAtOneBpm_ / bpm)));
  // Finds the beats again, as if the tempo had been known all the time.
  scores_.fill(0.0F);
  for (size_t i = recentStart_; i < kHistory; ++i) addScore(onsets_[i]);
  predictBeat();
}

// Music with a beat repeats its onsets after one, two or four beats. Noise has
// onsets as well, but they are unrelated. Tones that beat against each other
// repeat, but their onsets are weak compared to the sound.
void BeatTracker::measureConfidence() {
  float best = 0.0F;
  for (const float beats : {1.0F, 2.0F, 4.0F}) {
    float value = 0.0F;
    if (similarity(beats * lagAtOneBpm_ / bpm(), value)) best = std::max(best, value);
  }
  const float regularity = std::clamp((best - kUnrelated) / (kRegular - kUnrelated), 0.0F, 1.0F);
  confidence_ += (regularity * strength() - confidence_) * kConfidenceShare;
}

}  // namespace uniglow

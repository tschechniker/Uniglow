// SPDX-License-Identifier: GPL-3.0-or-later
// Based on BTrack 1.0.7, a real-time beat tracker by Adam Stark, Matthew Davies
// and Mark Plumbley, https://github.com/adamstark/BTrack
// Copyright (C) 2008-2014 Queen Mary University of London
//
// Changed for Uniglow in December 2026: single precision, no memory allocation,
// the FFT of Uniglow instead of other libraries, any sample rate, a tempo that
// is measured from the beats, a beat phase and a confidence. See DEPENDENCIES.md.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fft.h"

namespace uniglow {

// Finds the beats of music and predicts the next one. Assumes a tempo between
// 80 and 160 BPM: slower music has two beats for each real one, and faster music
// one for every two. The object takes about 30 KB.
class BeatTracker {
 public:
  // The time between two spectra. Between 6 and 33 ms.
  explicit BeatTracker(float hopSeconds);

  // Forgets the music, but not the beats that were counted.
  void reset();

  // Takes the spectrum of the latest Fft::kSize samples, with a Hann window.
  // The transform is also used for other calculations.
  void process(const Fft::Spectrum& spectrum, Fft& fft);

  uint32_t hops() const { return hops_; }  // since the last reset
  bool isBeat() const { return isBeat_; }  // in the latest hop
  float bpm() const;
  // 0 on a beat, just below 1 right before the next.
  float phase() const;
  // 0..1. Low for sounds without a regular beat and at the beginning.
  float confidence() const { return confidence_; }

 private:
  static constexpr size_t kHistory = 512;  // hops
  static constexpr size_t kMaxPeriod = 160;
  static constexpr size_t kLags = 128;
  static constexpr size_t kTempos = 41;  // 80, 82 ... 160 BPM
  static constexpr size_t kBeats = 9;
  using History = std::array<float, kHistory>;

  struct Bin {
    float magnitude = 0.0F;
    // The phases of the last two spectra as points on the unit circle.
    Complex last{1.0F, 0.0F};
    Complex beforeLast{1.0F, 0.0F};
  };

  float measureOnset(const Fft::Spectrum& spectrum);
  void addToHistory(float onset);
  void setPeriod(size_t period);
  float bestPastScore(const float* score) const;
  void predictBeat();
  void estimateTempo(Fft& fft);
  void correlate(Fft& fft);
  void measureConfidence();
  void rememberBeat();

  float hopSeconds_;
  float lagAtOneBpm_;  // hops per minute

  std::array<Bin, Fft::kBins> bins_;
  // The oldest values come first.
  History onsets_;
  History scores_;
  std::array<float, 2 * kMaxPeriod> pastWeights_;  // see bestPastScore()
  std::array<float, kLags> lagWeights_;
  std::array<float, kTempos> transitions_;  // by the distance of two tempos
  std::array<float, kTempos> tempos_;  // how likely each one is

  size_t period_ = 0;  // hops per beat
  int toPrediction_ = 0;
  int toBeat_ = 0;
  bool isBeat_ = false;

  uint32_t hops_ = 0;  // since the last reset
  std::array<uint32_t, kBeats> beats_;  // when they were, the latest one first
  size_t beatCount_ = 0;  // number of beats above
  float loudness_ = 0.0F;  // average sum of all magnitudes
  float confidence_ = 0.0F;

  // Working memory.
  History work_;
  Fft::Input padded_;
  Fft::Spectrum spectrum_;
  std::array<float, kHistory + kMaxPeriod> future_;
};

}  // namespace uniglow

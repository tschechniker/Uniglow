// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fft.h"

namespace uniglow {

// Compares the sound of the last seconds with the music before, to notice a new
// song that a DJ has blended in. Only looks at how loud the frequencies are
// compared to each other, so the volume does not matter. The object takes about
// 5 KB.
class SoundProfile {
 public:
  // The time between two spectra.
  explicit SoundProfile(float hopSeconds);

  // Forgets the music.
  void reset();

  // Takes the spectrum of the latest Fft::kSize samples, with a Hann window.
  void process(const Fft::Spectrum& spectrum);

  // 0..1. How much the last 40 seconds differ from the most similar part of the
  // two minutes before. Rises while a new song takes over, and falls again when
  // that song is known. Parts that return, for example a chorus, change little.
  // 0 until there is enough music to compare.
  float change() const { return change_; }

 private:
  static constexpr size_t kBands = 30;
  static constexpr size_t kRecent = 8;  // blocks of 5 seconds
  static constexpr size_t kGap = 6;     // not compared, both songs may be audible
  static constexpr size_t kPast = 24;
  static constexpr size_t kBlocks = kPast + kGap + kRecent;
  static constexpr uint32_t kSecondsPerBlock = 5;
  using Block = std::array<float, kBands>;  // decibels, 0 on average

  void finishSecond();
  void compare();
  // The block that is this many blocks old.
  const Block& block(size_t age) const {
    return blocks_[(next_ + kBlocks - 1 - age) % kBlocks];
  }
  Block average(size_t age) const;  // of kRecent blocks, the latest one has this age

  uint32_t hopsPerSecond_;
  std::array<uint16_t, kBands + 1> edges_{};  // of the bands, in frequencies of the spectrum
  size_t bandCount_ = 0;                      // fewer at low sample rates

  Block power_{};  // sums of the current second
  Block sum_{};    // of the seconds in the current block
  uint32_t hops_ = 0;
  uint32_t seconds_ = 0;
  std::array<Block, kBlocks> blocks_{};
  size_t next_ = 0;
  size_t count_ = 0;
  float change_ = 0.0F;
};

}  // namespace uniglow

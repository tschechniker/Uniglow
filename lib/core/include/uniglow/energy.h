// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fft.h"

namespace uniglow {

// Estimates how powerful music feels, from a ballad to a drop. Dense onsets and
// a strong bass count on a fixed scale that the volume does not change, so calm
// music stays calm all evening. The loudness only counts compared to the last
// minutes, which shows breaks. Single beats do not matter. The object takes
// less than 1 KB, and a spectrum about 30 logarithms.
class EnergyMeter {
 public:
  // The time between two spectra.
  explicit EnergyMeter(float hopSeconds);

  // Forgets the music.
  void reset();

  // Takes the spectrum of the latest Fft::kSize samples, with a Hann window.
  void process(const Fft::Spectrum& spectrum);

  // 0..1, an average of about the last 10 seconds. 0 without music.
  float value() const { return value_; }

 private:
  static constexpr size_t kBands = 30;

  float share(float seconds) const;

  float hopSeconds_;
  std::array<uint16_t, kBands + 1> edges_{};  // of the bands, in frequencies
  size_t bandCount_ = 0;
  size_t bassEnd_ = 0;  // the first frequency above the bass

  std::array<float, kBands> last_{};  // decibels
  float seconds_ = 0.0F;    // of music, up to the longest time that matters
  float loudness_ = 0.0F;   // power, average of a short time
  float onsets_ = 0.0F;     // decibels per hop and band
  float power_ = 0.0F;
  float bass_ = 0.0F;       // power
  float reference_ = 0.0F;  // decibels, the loudest music of the last minutes
  bool hasReference_ = false;
  float value_ = 0.0F;
};

}  // namespace uniglow

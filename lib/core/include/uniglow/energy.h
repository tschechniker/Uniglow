// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fft.h"

namespace uniglow {

// Estimates how powerful music feels, from a ballad to a drop. Dense onsets and
// a strong bass count, but never the volume, because most sources and inputs
// keep it level. The kind of music in the last minutes sets the middle, so calm
// music hardly becomes powerful. Around it, the value shows how the music differs
// from these minutes, so breaks and drops are visible in all kinds of music.
// Single beats do not matter. The object takes less than 1 KB, and a spectrum
// about 30 logarithms.
class EnergyMeter {
 public:
  // The time between two spectra.
  explicit EnergyMeter(float hopSeconds);

  // Forgets the music.
  void reset();
  // Call it in silence. Only keeps what is usual for the music.
  void pause();

  // Takes the spectrum of the latest Fft::kSize samples, with a Hann window.
  void process(const Fft::Spectrum& spectrum);

  // 0..1, an average of about the last 10 seconds. 0 in silence.
  float value() const { return value_; }

 private:
  static constexpr size_t kBands = 30;

  void compare(float elapsedSeconds);

  float hopSeconds_;
  std::array<uint16_t, kBands + 1> edges_{};  // of the bands, in frequencies
  size_t bandCount_ = 0;
  size_t bassEnd_ = 0;  // the first frequency above the bass

  std::array<float, kBands> last_{};  // decibels
  float seconds_ = 0.0F;   // of music since the last pause, as far as it matters
  float loudness_ = 0.0F;  // power, average of a short time
  float onsets_ = 0.0F;    // decibels per hop and band
  float power_ = 0.0F;
  float bass_ = 0.0F;  // power

  // What is usual, over some minutes.
  float usualSeconds_ = 0.0F;  // of music, as far as it matters
  float usualKind_ = 0.0F;     // 0 for calm music, 1 for powerful music
  float usualDrive_ = 0.0F;
  float variance_ = 0.0F;  // of the drive
  float value_ = 0.0F;
};

}  // namespace uniglow

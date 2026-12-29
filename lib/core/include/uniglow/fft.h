// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace uniglow {

// Fourier transform of a fixed number of real samples. All memory is inside
// the object, about 10 KB.
class Fft {
 public:
  static constexpr size_t kSize = 1024;
  static constexpr size_t kBins = kSize / 2;
  using Input = std::array<float, kSize>;
  using Powers = std::array<float, kBins>;

  Fft();

  // Fills in the squared magnitude for each frequency from 0 up to, but not
  // including, half the sample rate. A sine with the amplitude 1 that fits into
  // the window has the power (kSize / 2)^2.
  void transform(const Input& input, Powers& powers);

 private:
  static constexpr size_t kHalf = kSize / 2;

  struct Complex {
    float re = 0.0F;
    float im = 0.0F;
  };

  std::array<Complex, kHalf> roots_;  // e^(-2 pi i k / kSize)
  std::array<uint16_t, kHalf> reversed_;
  std::array<Complex, kHalf> data_;
};

}  // namespace uniglow

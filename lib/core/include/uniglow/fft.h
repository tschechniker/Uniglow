// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace uniglow {

struct Complex {
  float re = 0.0F;
  float im = 0.0F;
};

inline Complex operator*(Complex a, Complex b) {
  return {a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re};
}
inline Complex conjugate(Complex a) { return {a.re, -a.im}; }

// Fourier transform of a fixed number of real samples. All memory is inside
// the object, about 10 KB.
class Fft {
 public:
  static constexpr size_t kSize = 1024;
  static constexpr size_t kBins = kSize / 2;
  using Input = std::array<float, kSize>;
  // From 0 to half the sample rate, both included.
  using Spectrum = std::array<Complex, kBins + 1>;

  Fft();

  // A sine with the amplitude 1 that fits into the input has the magnitude
  // kSize / 2.
  void transform(const Input& input, Spectrum& spectrum);

 private:
  static constexpr size_t kHalf = kSize / 2;

  std::array<Complex, kHalf> roots_;  // e^(-2 pi i k / kSize)
  std::array<uint16_t, kHalf> reversed_;
  std::array<Complex, kHalf> data_;
};

}  // namespace uniglow

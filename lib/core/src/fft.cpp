// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/fft.h"

#include <cmath>

namespace uniglow {

Fft::Fft() {
  constexpr double kTau = 6.283185307179586;
  size_t reversed = 0;
  for (size_t i = 0; i < kHalf; ++i) {
    const double angle = -kTau * static_cast<double>(i) / static_cast<double>(kSize);
    roots_[i] = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
    // Counts up with the bits in reverse order.
    reversed_[i] = static_cast<uint16_t>(reversed);
    size_t bit = kHalf / 2;
    while (bit > 0 && (reversed & bit) != 0) {
      reversed ^= bit;
      bit /= 2;
    }
    reversed |= bit;
  }
}

// Real samples need only half the work: even ones become the real parts and odd
// ones the imaginary parts of a transform of half the size.
void Fft::transform(const Input& input, Powers& powers) {
  for (size_t i = 0; i < kHalf; ++i) {
    data_[reversed_[i]] = {input[2 * i], input[2 * i + 1]};
  }
  for (size_t length = 1; length < kHalf; length *= 2) {
    const size_t step = kHalf / length;  // between the roots of this stage
    for (size_t start = 0; start < kHalf; start += 2 * length) {
      for (size_t i = 0; i < length; ++i) {
        Complex& a = data_[start + i];
        Complex& b = data_[start + i + length];
        const Complex root = roots_[i * step];
        const Complex turned = {b.re * root.re - b.im * root.im, b.re * root.im + b.im * root.re};
        b = {a.re - turned.re, a.im - turned.im};
        a = {a.re + turned.re, a.im + turned.im};
      }
    }
  }
  // Separates the transforms of the even and odd samples and combines them.
  for (size_t k = 0; k < kBins; ++k) {
    const Complex a = data_[k];
    const Complex b = data_[(kHalf - k) % kHalf];
    const Complex even = {(a.re + b.re) / 2.0F, (a.im - b.im) / 2.0F};
    const Complex odd = {(a.im + b.im) / 2.0F, (b.re - a.re) / 2.0F};
    const Complex root = roots_[k];
    const float re = even.re + odd.re * root.re - odd.im * root.im;
    const float im = even.im + odd.re * root.im + odd.im * root.re;
    powers[k] = re * re + im * im;
  }
}

}  // namespace uniglow

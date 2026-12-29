// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <complex>
#include <memory>

#include "uniglow/fft.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr double kTau = 6.283185307179586;

static void test_matches_the_definition() {
  const auto fft = std::make_unique<Fft>();
  Fft::Input input;
  uint32_t random = 1;
  for (float& sample : input) {
    random = random * 1664525U + 1013904223U;
    sample = static_cast<float>(random >> 16) / 32768.0F - 1.0F;
  }
  Fft::Powers powers;
  for (int round = 0; round < 2; ++round) {  // nothing may be left from before
    fft->transform(input, powers);
    for (size_t k = 0; k < Fft::kBins; ++k) {
      std::complex<double> sum = 0.0;
      for (size_t i = 0; i < Fft::kSize; ++i) {
        sum += static_cast<double>(input[i]) *
               std::polar(1.0, -kTau * static_cast<double>(k * i % Fft::kSize) / Fft::kSize);
      }
      TEST_ASSERT_FLOAT_WITHIN(0.02F, static_cast<float>(std::norm(sum)), powers[k]);
    }
  }
}

static void test_sine_has_one_frequency() {
  const auto fft = std::make_unique<Fft>();
  for (const size_t frequency : {1U, 2U, 100U, 511U}) {
    Fft::Input input;
    for (size_t i = 0; i < Fft::kSize; ++i) {
      input[i] = static_cast<float>(
          std::sin(kTau * static_cast<double>(frequency * i % Fft::kSize) / Fft::kSize));
    }
    Fft::Powers powers;
    fft->transform(input, powers);
    for (size_t k = 0; k < Fft::kBins; ++k) {
      TEST_ASSERT_FLOAT_WITHIN(1.0F, k == frequency ? 512.0F * 512.0F : 0.0F, powers[k]);
    }
  }
}

static void test_constant_and_silence() {
  const auto fft = std::make_unique<Fft>();
  Fft::Input input;
  Fft::Powers powers;
  input.fill(0.0F);
  fft->transform(input, powers);
  for (const float power : powers) TEST_ASSERT_EQUAL_FLOAT(0.0F, power);
  input.fill(1.0F);
  fft->transform(input, powers);
  TEST_ASSERT_EQUAL_FLOAT(1024.0F * 1024.0F, powers[0]);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 0.0F, powers[1]);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_matches_the_definition);
  RUN_TEST(test_sine_has_one_frequency);
  RUN_TEST(test_constant_and_silence);
  return UNITY_END();
}

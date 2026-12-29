// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

#include "uniglow/audio.h"
#include "uniglow/energy.h"
#include "uniglow/jockey.h"

using namespace uniglow;

constexpr uint32_t kRate = 48000;
constexpr double kTau = 6.283185307179586;
constexpr float kNormal = 1.0F / 3.0F;  // the limits of the automation
constexpr float kStrong = 2.0F / 3.0F;

// Short generated music. All values are amplitudes.
struct Music {
  double pad;   // a chord that changes slowly
  double kick;  // on every beat of 125 BPM
  double hat;   // four times per beat
};
constexpr Music kBallad = {0.3, 0.0, 0.0};
constexpr Music kGroove = {0.15, 0.3, 0.06};
constexpr Music kDrop = {0.1, 0.5, 0.2};

class Player {
 public:
  explicit Player(uint32_t rate = kRate)
      : rate_(rate), analysis_(std::make_unique<AudioAnalysis>(rate)) {}

  float play(const Music& music, double seconds, double volume = 1.0) {
    int16_t block[256];
    size_t filled = 0;
    const auto count = static_cast<size_t>(seconds * rate_);
    for (size_t i = 0; i < count; ++i) {
      block[filled++] =
          static_cast<int16_t>(std::clamp(next(music) * volume, -1.0, 1.0) * 32767);
      if (filled < 256 && i + 1 < count) continue;
      const float value = analysis_->process(block, filled).energy;
      TEST_ASSERT_TRUE(value >= 0.0F && value <= 1.0F);
      steepest_ = std::max(steepest_, std::abs(value - last_));
      last_ = value;
      filled = 0;
    }
    return last_;
  }

  // The largest step between two blocks since the last call.
  float takeSteepest() {
    const float result = steepest_;
    steepest_ = 0.0F;
    return result;
  }
  AudioAnalysis& analysis() { return *analysis_; }

 private:
  double next(const Music& music) {
    const double time = static_cast<double>(position_++) / rate_;
    random_ = random_ * 1664525U + 1013904223U;
    const double noise = (random_ >> 16) / 32768.0 - 1.0;
    const double beat = std::fmod(time, 0.48);
    const double swell = 0.8 + 0.2 * std::sin(kTau * time / 7.0);
    const double chord =
        (std::sin(kTau * 262 * time) + std::sin(kTau * 330 * time) + std::sin(kTau * 392 * time)) / 3;
    return music.pad * swell * chord +
           music.kick * std::exp(-beat * 12) * std::sin(kTau * 55 * beat) +
           music.hat * std::exp(-std::fmod(time, 0.12) * 60) * noise + 0.0005 * noise;
  }

  uint32_t rate_;
  std::unique_ptr<AudioAnalysis> analysis_;
  uint64_t position_ = 0;
  uint32_t random_ = 1;
  float last_ = 0.0F;
  float steepest_ = 0.0F;
};

void setUp() {}
void tearDown() {}

static void test_calm_and_powerful_music_differ() {
  for (const uint32_t rate : {44100U, 48000U}) {
    TEST_ASSERT_LESS_THAN_FLOAT(kNormal, Player(rate).play(kBallad, 20));
    const float groove = Player(rate).play(kGroove, 20);
    TEST_ASSERT_GREATER_THAN_FLOAT(kNormal, groove);
    TEST_ASSERT_LESS_THAN_FLOAT(kStrong, groove);
    // Without other music to compare, it is not extreme.
    TEST_ASSERT_GREATER_THAN_FLOAT(groove + 0.1F, Player(rate).play(kDrop, 20));
  }
}

static void test_volume_does_not_matter() {
  for (const Music& music : {kBallad, kGroove, kDrop}) {
    TEST_ASSERT_FLOAT_WITHIN(0.05F, Player().play(music, 20, 1.0), Player().play(music, 20, 0.1));
  }
}

// Also when it stays calm all evening.
static void test_ballads_never_become_powerful() {
  Player player;
  for (int i = 0; i < 20; ++i) TEST_ASSERT_LESS_THAN_FLOAT(kNormal, player.play(kBallad, 10));
}

static void test_break_and_drop_show_within_seconds() {
  Player player;
  player.play(kDrop, 30);
  TEST_ASSERT_LESS_THAN_FLOAT(kNormal, player.play(kBallad, 10));
  TEST_ASSERT_GREATER_THAN_FLOAT(kStrong, player.play(kDrop, 10));
}

// Sources and inputs often keep the volume level, so it must not matter at all.
static void test_changes_of_the_volume_do_not_matter() {
  Player player;
  const float usual = player.play(kGroove, 60);
  for (const double volume : {0.2, 1.0, 0.1}) {
    TEST_ASSERT_FLOAT_WITHIN(0.12F, usual, player.play(kGroove, 20, volume));
  }
}

// The absolute difference between the parts is small, as in many pop songs.
static void test_small_differences_show_in_music_that_changes_little() {
  constexpr Music kVerse = {0.15, 0.22, 0.06};
  constexpr Music kChorus = {0.15, 0.4, 0.07};
  Player player;
  for (int i = 0; i < 4; ++i) {
    player.play(kVerse, 30);
    player.play(kChorus, 30);
  }
  const float verse = player.play(kVerse, 25);
  TEST_ASSERT_GREATER_THAN_FLOAT(verse + 0.25F, player.play(kChorus, 25));
}

static void test_music_that_never_changes_stays_in_the_middle() {
  Player player;
  player.play(kGroove, 60);
  for (int i = 0; i < 30; ++i) {
    const float value = player.play(kGroove, 10);
    TEST_ASSERT_TRUE(value > kNormal && value < kStrong);
  }
}

// Otherwise every song would start in the middle after a short pause.
static void test_pause_keeps_what_is_usual() {
  Player player;
  for (int i = 0; i < 3; ++i) {
    player.play(kBallad, 20);
    player.play(kDrop, 40);
  }
  TEST_ASSERT_EQUAL_FLOAT(0.0F, player.play({0, 0, 0}, 5));
  TEST_ASSERT_LESS_THAN_FLOAT(kNormal, player.play(kBallad, 8));
}

static void test_single_beats_do_not_matter() {
  Player player;
  player.play(kDrop, 20);
  player.takeSteepest();
  const float before = player.play(kDrop, 0.1);
  for (int i = 0; i < 48; ++i) TEST_ASSERT_FLOAT_WITHIN(0.1F, before, player.play(kDrop, 0.1));
  TEST_ASSERT_LESS_THAN_FLOAT(0.05F, player.takeSteepest());
}

static void test_a_loud_bang_changes_no_scene() {
  Player player;
  player.play(kDrop, 20);
  player.play(kBallad, 60);
  EnergySteps steps;
  const auto follow = [&](const Music& music, double seconds) {
    bool hasChanged = false;
    for (double time = 0; time < seconds; time += 0.1) {
      hasChanged = steps.update(100, false, player.play(music, 0.1)) || hasChanged;
    }
    return hasChanged;
  };
  follow(kBallad, 10);
  TEST_ASSERT_TRUE(steps.level() == EnergyLevel::Calm);
  TEST_ASSERT_FALSE(follow({0.3, 0.9, 0.5}, 0.2));
  TEST_ASSERT_FALSE(follow(kBallad, 30));
}

static void test_silence_and_reset_start_again() {
  Player player;
  player.play(kDrop, 20);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, player.play({0, 0, 0}, 5));
  TEST_ASSERT_TRUE(player.analysis().features().silence);
  TEST_ASSERT_LESS_THAN_FLOAT(kNormal, player.play(kBallad, 6));
  player.play(kDrop, 20);
  player.analysis().reset();
  TEST_ASSERT_EQUAL_FLOAT(0.0F, player.analysis().features().energy);
}

static void test_overdriven_input_stays_in_range() {
  TEST_ASSERT_GREATER_THAN_FLOAT(kNormal, Player().play(kDrop, 20, 20.0));
}

// Damaged spectra must not have a lasting effect.
static void test_ignores_what_is_not_a_number() {
  EnergyMeter meter(512.0F / 44100.0F);
  Fft::Spectrum spectrum{};
  meter.process(spectrum);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, meter.value());
  uint32_t random = 1;
  const auto playNoise = [&](int hops) {
    for (int i = 0; i < hops; ++i) {
      for (Complex& value : spectrum) {
        random = random * 1664525U + 1013904223U;
        value.re = static_cast<float>(random >> 16) / 65536.0F;
      }
      meter.process(spectrum);
    }
  };
  playNoise(400);
  const float before = meter.value();
  for (const float broken : {NAN, INFINITY}) {
    spectrum[100].re = broken;
    meter.process(spectrum);
  }
  TEST_ASSERT_EQUAL_FLOAT(before, meter.value());
  playNoise(400);
  TEST_ASSERT_TRUE(std::isfinite(meter.value()));
}

static void test_unusual_rates_are_safe() {
  for (const float seconds : {0.000001F, 0.0001F, 0.5F}) {
    EnergyMeter meter(seconds);
    Fft::Spectrum spectrum{};
    for (Complex& value : spectrum) value.re = 1.0F;
    for (int i = 0; i < 100; ++i) meter.process(spectrum);
    TEST_ASSERT_TRUE(meter.value() >= 0.0F && meter.value() <= 1.0F);
  }
}

static void test_simulation_uses_the_level() {
  SimulatedFeatures simulation;
  simulation.setLevel(0.4F);
  TEST_ASSERT_EQUAL_FLOAT(0.4F, simulation.update(0).energy);
  simulation.setSilence(true);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, simulation.update(25).energy);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_calm_and_powerful_music_differ);
  RUN_TEST(test_volume_does_not_matter);
  RUN_TEST(test_ballads_never_become_powerful);
  RUN_TEST(test_break_and_drop_show_within_seconds);
  RUN_TEST(test_changes_of_the_volume_do_not_matter);
  RUN_TEST(test_small_differences_show_in_music_that_changes_little);
  RUN_TEST(test_music_that_never_changes_stays_in_the_middle);
  RUN_TEST(test_pause_keeps_what_is_usual);
  RUN_TEST(test_single_beats_do_not_matter);
  RUN_TEST(test_a_loud_bang_changes_no_scene);
  RUN_TEST(test_silence_and_reset_start_again);
  RUN_TEST(test_overdriven_input_stays_in_range);
  RUN_TEST(test_ignores_what_is_not_a_number);
  RUN_TEST(test_unusual_rates_are_safe);
  RUN_TEST(test_simulation_uses_the_level);
  return UNITY_END();
}

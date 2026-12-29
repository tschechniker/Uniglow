// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>

#include "uniglow/audio.h"
#include "uniglow/sound_profile.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr uint32_t kRate = 48000;
constexpr double kTau = 6.283185307179586;
constexpr float kLimit = 0.5F;      // the default of the automation
constexpr float kFamiliar = 0.35F;  // the automation is ready for the next song

// Short generated music: a kick, a hat and a chord on every beat of 125 BPM.
struct Song {
  double kickHz;
  double chordHz;
  double chord;  // amplitudes
  double hat;
  double noiseShare;  // how dull the hat is, 0..1
};
constexpr Song kFirst = {50, 220, 0.12, 0.05, 0.0};
constexpr Song kChorus = {50, 330, 0.2, 0.15, 0.0};
constexpr Song kSecond = {80, 740, 0.05, 0.3, 0.7};

class Player {
 public:
  explicit Player(uint32_t rate = kRate)
      : rate_(rate), analysis_(std::make_unique<AudioAnalysis>(rate)) {}

  // Fades from one song to the other. Returns the largest change.
  float play(const Song& from, const Song& to, double seconds, double volume = 1.0) {
    float largest = 0.0F;
    const auto count = static_cast<size_t>(seconds * rate_);
    int16_t block[512];
    size_t filled = 0;
    for (size_t i = 0; i < count; ++i) {
      const double share = static_cast<double>(i) / static_cast<double>(count);
      const double sample = (1 - share) * at(from) + share * at(to);
      ++position_;
      block[filled++] = static_cast<int16_t>(std::clamp(sample * volume, -1.0, 1.0) * 32767);
      if (filled < 512 && i + 1 < count) continue;
      largest = std::max(largest, analysis_->process(block, filled).soundChange);
      filled = 0;
    }
    return largest;
  }
  float play(const Song& song, double seconds, double volume = 1.0) {
    return play(song, song, seconds, volume);
  }

  float change() const { return analysis_->features().soundChange; }
  AudioAnalysis& analysis() { return *analysis_; }

 private:
  double at(const Song& song) {
    const double time = static_cast<double>(position_) / rate_;
    const double t = std::fmod(time, 0.48);
    random_ = random_ * 1664525U + 1013904223U;
    const double noise = (random_ >> 16) / 32768.0 - 1.0;
    dull_ += (noise - dull_) * 0.2;
    double sample = 0.4 * std::exp(-t * 15) * std::sin(kTau * song.kickHz * t);
    for (const double ratio : {1.0, 1.25, 1.5, 2.0}) {
      sample += song.chord / 2 * std::sin(kTau * song.chordHz * ratio * time);
    }
    const double hat = (1 - song.noiseShare) * noise + song.noiseShare * dull_;
    return sample + song.hat * std::exp(-std::fmod(t + 0.24, 0.48) * 30) * hat;
  }

  uint32_t rate_;
  std::unique_ptr<AudioAnalysis> analysis_;
  uint64_t position_ = 0;
  uint32_t random_ = 1;
  double dull_ = 0.0;
};

static void test_blended_song_is_noticed() {
  for (const uint32_t rate : {44100U, 48000U}) {
    Player player(rate);
    TEST_ASSERT_LESS_THAN_FLOAT(kFamiliar, player.play(kFirst, 150));
    // Within a minute after the middle of the blend.
    TEST_ASSERT_GREATER_THAN_FLOAT(kLimit, std::max(player.play(kFirst, kSecond, 30),
                                                    player.play(kSecond, 45)));
    // Later, the new song is familiar.
    player.play(kSecond, 150);
    TEST_ASSERT_LESS_THAN_FLOAT(kFamiliar, player.change());
  }
}

static void test_repeated_parts_are_familiar() {
  Player player;
  for (int i = 0; i < 2; ++i) {
    player.play(kFirst, 40);
    player.play(kChorus, 40);
  }
  for (int i = 0; i < 2; ++i) {
    TEST_ASSERT_LESS_THAN_FLOAT(kLimit, player.play(kFirst, 40));
    TEST_ASSERT_LESS_THAN_FLOAT(kLimit, player.play(kChorus, 40));
  }
}

static void test_volume_does_not_matter() {
  Player player;
  player.play(kFirst, 120);
  TEST_ASSERT_LESS_THAN_FLOAT(kFamiliar, player.play(kFirst, 60, 0.1));
  TEST_ASSERT_LESS_THAN_FLOAT(kFamiliar, player.play(kFirst, 60));
}

static void test_needs_some_music_first() {
  Player player;
  TEST_ASSERT_EQUAL_FLOAT(0.0F, player.play(kFirst, 50));
  TEST_ASSERT_EQUAL_FLOAT(0.0F, player.play(kSecond, 50));
}

static void test_silence_and_reset_forget_the_music() {
  constexpr Song kNothing = {50, 220, 0, 0, 0};
  for (const bool isSilence : {true, false}) {
    Player player;
    player.play(kFirst, 150);
    player.play(kSecond, 40);
    TEST_ASSERT_GREATER_THAN_FLOAT(0.0F, player.change());
    if (isSilence) {
      player.play(kNothing, 3, 0.0);
    } else {
      player.analysis().reset();
    }
    TEST_ASSERT_EQUAL_FLOAT(0.0F, player.change());
    TEST_ASSERT_EQUAL_FLOAT(0.0F, player.play(kFirst, 100));
  }
}

static void test_survives_extreme_input() {
  for (const float hopSeconds : {0.0001F, 0.0107F, 0.0333F, 2.0F}) {
    SoundProfile profile(hopSeconds);
    auto spectrum = std::make_unique<Fft::Spectrum>();
    const float values[] = {0.0F, 1e-30F, 1.0F, 1e18F, 1e30F, NAN, INFINITY, 1.0F};
    for (const float value : values) {
      spectrum->fill({value, value});
      for (int i = 0; i < 20000; ++i) profile.process(*spectrum);
      TEST_ASSERT_TRUE(profile.change() >= 0.0F && profile.change() <= 1.0F);
    }
    profile.reset();
    TEST_ASSERT_EQUAL_FLOAT(0.0F, profile.change());
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_blended_song_is_noticed);
  RUN_TEST(test_repeated_parts_are_familiar);
  RUN_TEST(test_volume_does_not_matter);
  RUN_TEST(test_needs_some_music_first);
  RUN_TEST(test_silence_and_reset_forget_the_music);
  RUN_TEST(test_survives_extreme_input);
  return UNITY_END();
}

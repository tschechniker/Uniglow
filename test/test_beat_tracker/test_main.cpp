// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "uniglow/beat_tracker.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr double kTau = 6.283185307179586;
constexpr size_t kHop = Fft::kSize / 2;

using Samples = std::vector<double>;

class Random {
 public:
  explicit Random(uint32_t seed = 1) : state_(seed) {}
  double operator()() {  // -1..1
    state_ = state_ * 1664525U + 1013904223U;
    return (state_ >> 16) / 32768.0 - 1.0;
  }

 private:
  uint32_t state_;
};

template <typename Sound>
static void add(Samples& samples, double rate, double at, double length, Sound sound) {
  const auto start = static_cast<size_t>(at * rate);
  const auto count = static_cast<size_t>(length * rate);
  for (size_t i = 0; i < count && start + i < samples.size(); ++i) {
    samples[start + i] += sound(static_cast<double>(i) / rate);
  }
}

// Drums and a bass line that begin with a beat.
static Samples makeSong(double bpm, double seconds, bool isSyncopated, double rate) {
  Random random;
  Samples samples(static_cast<size_t>(seconds * rate));
  const double period = 60.0 / bpm;
  const auto kick = [](double t) {
    return 0.6 * std::exp(-t * 18) * std::sin(kTau * (50 * t + 3 * (1 - std::exp(-t * 30))));
  };
  const auto snare = [&](double t) {
    return 0.35 * std::exp(-t * 22) * (random() * 0.7 + 0.3 * std::sin(kTau * 190 * t));
  };
  const auto hat = [&](double t) { return 0.12 * std::exp(-t * 70) * random(); };
  for (int beat = 0; beat * period < seconds; ++beat) {
    const double at = beat * period;
    if (!isSyncopated || beat % 4 == 0) add(samples, rate, at, 0.3, kick);
    if (isSyncopated && beat % 4 == 2) add(samples, rate, at + period / 2, 0.3, kick);
    if (beat % 2 == 1) add(samples, rate, at, 0.25, snare);
    add(samples, rate, at, 0.06, hat);
    add(samples, rate, at + period * 0.5, 0.06, hat);
    const double note = 55 * std::pow(2, (beat / 4 * 5 % 12) / 12.0);
    add(samples, rate, at + (isSyncopated ? period * 0.25 : 0), period * 0.9, [note](double t) {
      return 0.15 * std::exp(-t * 3) *
             (std::sin(kTau * note * t) + 0.5 * std::sin(kTau * 2 * note * t) +
              0.3 * std::sin(kTau * 4 * note * t));
    });
  }
  return samples;
}

struct Result {
  std::vector<uint32_t> beats;  // in hops
  float bpm = 0.0F;
  float lowestConfidence = 1.0F;  // of the second half
  float highestConfidence = 0.0F;
  float largestPhase = 0.0F;
  float phaseAtBeats = 0.0F;
};

class Listener {
 public:
  explicit Listener(double rate) : tracker_(static_cast<float>(kHop / rate)) {}

  Result listen(const Samples& samples) {
    Result result;
    const size_t hops = samples.size() / kHop;
    for (size_t hop = 0; hop < hops; ++hop) {
      std::copy(history_.begin() + kHop, history_.end(), history_.begin());
      for (size_t i = 0; i < kHop; ++i) {
        history_[kHop + i] = static_cast<float>(samples[hop * kHop + i]);
      }
      Fft::Input input;
      for (size_t i = 0; i < input.size(); ++i) {
        const double window = 0.5 - 0.5 * std::cos(kTau * static_cast<double>(i) / Fft::kSize);
        input[i] = history_[i] * static_cast<float>(window);
      }
      fft_.transform(input, spectrum_);
      tracker_.process(spectrum_, fft_);
      result.largestPhase = std::max(result.largestPhase, tracker_.phase());
      if (tracker_.isBeat()) {
        result.beats.push_back(static_cast<uint32_t>(hop));
        result.phaseAtBeats = std::max(result.phaseAtBeats, tracker_.phase());
      }
      if (hop < hops / 2) continue;
      result.lowestConfidence = std::min(result.lowestConfidence, tracker_.confidence());
      result.highestConfidence = std::max(result.highestConfidence, tracker_.confidence());
    }
    result.bpm = tracker_.bpm();
    return result;
  }

  BeatTracker& tracker() { return tracker_; }

 private:
  Fft fft_;
  Fft::Input history_{};
  Fft::Spectrum spectrum_{};
  BeatTracker tracker_;
};

static Result listen(const Samples& samples, double rate) {
  return std::make_unique<Listener>(rate)->listen(samples);
}

// The beats that the original BTrack 1.0.7 finds in the same songs.
constexpr uint32_t kOriginal85[] = {
    40, 90, 124, 183, 244, 305, 365, 426, 487, 548, 609, 669, 730, 791, 852, 913, 973, 1034,
    1095, 1156, 1217, 1277, 1338, 1399, 1460, 1521, 1581, 1642, 1703};
constexpr uint32_t kOriginal128[] = {
    40, 81, 121, 162, 202, 242, 283, 323, 363, 404, 444, 484, 525, 565, 606, 646, 686, 727,
    767, 807, 848, 888, 929, 969, 1009, 1050, 1090, 1130, 1171, 1211, 1252, 1292, 1332,
    1373, 1413, 1453, 1494, 1534, 1575, 1615, 1655, 1696};
constexpr uint32_t kOriginal155[] = {
    40, 70, 101, 133, 167, 200, 233, 267, 300, 334, 367, 400, 433, 467, 500, 534, 567, 600,
    634, 667, 700, 734, 767, 800, 834, 867, 900, 934, 967, 1000, 1034, 1067, 1100, 1134,
    1167, 1200, 1234, 1267, 1300, 1334, 1367, 1401, 1434, 1467, 1500, 1534, 1567, 1601,
    1634, 1667, 1700};

template <size_t N>
static void expectBeats(const uint32_t (&expected)[N], const Samples& song) {
  const Result result = listen(song, 44100);
  TEST_ASSERT_EQUAL_size_t(N, result.beats.size());
  for (size_t i = 0; i < N; ++i) TEST_ASSERT_UINT32_WITHIN(1, expected[i], result.beats[i]);
}

static void test_finds_the_same_beats_as_the_original() {
  expectBeats(kOriginal85, makeSong(85, 20, true, 44100));
  expectBeats(kOriginal128, makeSong(128, 20, false, 44100));
  expectBeats(kOriginal155, makeSong(155, 20, true, 44100));
}

static void test_beats_match_the_music() {
  for (const double rate : {44100.0, 48000.0}) {
    for (const double bpm : {85.0, 100.0, 120.0, 140.0, 155.0}) {
      const Result result = listen(makeSong(bpm, 24, false, rate), rate);
      TEST_ASSERT_FLOAT_WITHIN(1.0F, static_cast<float>(bpm), result.bpm);
      TEST_ASSERT_GREATER_THAN_FLOAT(0.9F, result.lowestConfidence);
      TEST_ASSERT_LESS_THAN_FLOAT(1.0F, result.largestPhase);
      TEST_ASSERT_EQUAL_FLOAT(0.0F, result.phaseAtBeats);
      for (const uint32_t beat : result.beats) {
        const double position = beat * kHop / rate * bpm / 60;
        if (position < 16) continue;
        TEST_ASSERT_FLOAT_WITHIN(0.1F, 0.0F, static_cast<float>(position - std::round(position)));
      }
    }
  }
}

static void test_other_tempos_are_doubled_or_halved() {
  TEST_ASSERT_FLOAT_WITHIN(1.0F, 140.0F, listen(makeSong(70, 24, false, 48000), 48000).bpm);
  TEST_ASSERT_FLOAT_WITHIN(1.0F, 87.0F, listen(makeSong(174, 24, false, 48000), 48000).bpm);
}

static void test_follows_a_new_song() {
  const auto listener = std::make_unique<Listener>(48000);
  TEST_ASSERT_FLOAT_WITHIN(1.0F, 100.0F, listener->listen(makeSong(100, 20, false, 48000)).bpm);
  const Result result = listener->listen(makeSong(135, 24, false, 48000));
  TEST_ASSERT_FLOAT_WITHIN(1.0F, 135.0F, result.bpm);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.9F, result.lowestConfidence);
}

static void test_finds_a_new_song_within_seconds() {
  constexpr double kSongs[][2] = {{100, 135}, {135, 100}, {85, 150}, {150, 85}, {120, 128}};
  for (const auto& [before, after] : kSongs) {
    for (const bool isSyncopated : {false, true}) {
      const auto listener = std::make_unique<Listener>(48000);
      listener->listen(makeSong(before, 20.3, isSyncopated, 48000));
      const auto expected = static_cast<float>(after);
      const Result result = listener->listen(makeSong(after, 6, isSyncopated, 48000));
      TEST_ASSERT_FLOAT_WITHIN(0.02F * expected, expected, result.bpm);
      TEST_ASSERT_GREATER_THAN_FLOAT(0.6F, listener->tracker().confidence());
    }
  }
}

static void test_keeps_the_tempo_when_the_rhythm_changes() {
  for (const double bpm : {90.0, 120.0, 150.0}) {
    const auto listener = std::make_unique<Listener>(48000);
    listener->listen(makeSong(bpm, 12, false, 48000));
    const auto expected = static_cast<float>(bpm);
    for (int part = 0; part < 12; ++part) {
      const double fourBeats = 4 * 60.0 / bpm;
      const Result result = listener->listen(makeSong(bpm, fourBeats, part % 2 == 0, 48000));
      TEST_ASSERT_FLOAT_WITHIN(0.03F * expected, expected, result.bpm);
    }
  }
}

static void test_sounds_without_a_beat_are_uncertain() {
  constexpr double kRate = 48000;
  for (const uint32_t seed : {1U, 2U, 3U}) {
    Random random(seed * 7919);
    Samples noise(static_cast<size_t>(20 * kRate));
    for (double& sample : noise) sample = random() * 0.3;
    TEST_ASSERT_LESS_THAN_FLOAT(0.1F, listen(noise, kRate).highestConfidence);

    // Tones at random times, like the syllables of a speaker.
    Samples speech(static_cast<size_t>(20 * kRate));
    for (double at = 0; at < 19.5; at += 0.32 + 0.2 * random()) {
      const double tone = 150 + 100 * random();
      add(speech, kRate, at, 0.25, [tone](double t) {
        return 0.2 * std::sin(kTau * 2 * t) *
               (std::sin(kTau * tone * t) + 0.5 * std::sin(kTau * 5 * tone * t));
      });
    }
    TEST_ASSERT_LESS_THAN_FLOAT(0.6F, listen(speech, kRate).highestConfidence);
  }
  Samples tone(static_cast<size_t>(20 * kRate));
  add(tone, kRate, 0, 20, [](double t) { return 0.3 * std::sin(kTau * 440 * t); });
  TEST_ASSERT_LESS_THAN_FLOAT(0.1F, listen(tone, kRate).highestConfidence);
}

static void test_silence_and_reset() {
  const auto listener = std::make_unique<Listener>(48000);
  listener->listen(makeSong(120, 10, false, 48000));
  TEST_ASSERT_GREATER_THAN_FLOAT(0.6F, listener->tracker().confidence());
  listener->tracker().reset();
  TEST_ASSERT_EQUAL_FLOAT(0.0F, listener->tracker().confidence());
  TEST_ASSERT_EQUAL_FLOAT(0.0F, listener->tracker().phase());
  const Result result = listener->listen(Samples(48000 * 10));
  TEST_ASSERT_LESS_THAN_FLOAT(0.1F, result.highestConfidence);
  TEST_ASSERT_TRUE(std::isfinite(result.bpm));
}

static void test_survives_extreme_input() {
  Random random;
  for (const double rate : {1000.0, 8000.0, 192000.0}) {
    Samples loud(512 * 2000);
    for (double& sample : loud) sample = random() > 0 ? 1 : -1;
    const Result result = listen(loud, rate);
    TEST_ASSERT_TRUE(std::isfinite(result.bpm) && result.bpm > 0.0F);
    TEST_ASSERT_TRUE(result.highestConfidence >= 0.0F && result.highestConfidence <= 1.0F);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_finds_the_same_beats_as_the_original);
  RUN_TEST(test_beats_match_the_music);
  RUN_TEST(test_other_tempos_are_doubled_or_halved);
  RUN_TEST(test_follows_a_new_song);
  RUN_TEST(test_finds_a_new_song_within_seconds);
  RUN_TEST(test_keeps_the_tempo_when_the_rhythm_changes);
  RUN_TEST(test_sounds_without_a_beat_are_uncertain);
  RUN_TEST(test_silence_and_reset);
  RUN_TEST(test_survives_extreme_input);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <string>

#include "uniglow/audio.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static AudioFeatures runUntil(SimulatedFeatures& source, uint32_t fromMs, uint32_t toMs) {
  AudioFeatures features;
  for (uint32_t now = fromMs; now != toMs; now += 25) features = source.update(now);
  return source.update(toMs);
}

static void test_features_default_to_silence() {
  const AudioFeatures features;
  TEST_ASSERT_TRUE(features.silence);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, features.bpmConfidence);
}

static void test_beats_match_the_tempo() {
  SimulatedFeatures source;
  source.setBpm(128.0F);
  const AudioFeatures features = runUntil(source, 0, 60000);
  TEST_ASSERT_EQUAL_UINT32(128, features.beatCount);
  TEST_ASSERT_EQUAL_FLOAT(128.0F, features.bpm);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, features.bpmConfidence);
  TEST_ASSERT_FALSE(features.silence);
}

static void test_first_update_does_not_count_the_time_before() {
  SimulatedFeatures source;
  TEST_ASSERT_EQUAL_UINT32(0, source.update(1000000).beatCount);
}

static void test_beats_continue_across_the_time_overflow() {
  SimulatedFeatures source;  // 120 BPM
  const uint32_t start = 0U - 1000U;
  TEST_ASSERT_EQUAL_UINT32(4, runUntil(source, start, 1000).beatCount);
}

static void test_long_gap_counts_all_beats() {
  SimulatedFeatures source;
  source.update(0);
  TEST_ASSERT_EQUAL_UINT32(7200, source.update(3600000).beatCount);
}

static void test_bass_is_loudest_on_the_beat() {
  SimulatedFeatures source;
  const AudioFeatures onBeat = source.update(0);
  const AudioFeatures offBeat = source.update(400);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, onBeat.beatPhase);
  TEST_ASSERT_EQUAL_FLOAT(0.8F, offBeat.beatPhase);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, onBeat.bass);
  TEST_ASSERT_TRUE(offBeat.bass < 0.1F);
  TEST_ASSERT_TRUE(offBeat.level < onBeat.level);
  TEST_ASSERT_TRUE(offBeat.mid < onBeat.mid);
  TEST_ASSERT_TRUE(offBeat.treble < onBeat.treble);
  TEST_ASSERT_TRUE(onBeat.level <= 1.0F);
}

static void test_silence_stops_beats_and_levels() {
  SimulatedFeatures source;
  runUntil(source, 0, 1000);
  source.setSilence(true);
  const AudioFeatures silent = runUntil(source, 1000, 5000);
  TEST_ASSERT_TRUE(silent.silence);
  TEST_ASSERT_EQUAL_UINT32(2, silent.beatCount);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, silent.level);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, silent.bpmConfidence);
  source.setSilence(false);
  TEST_ASSERT_EQUAL_UINT32(4, runUntil(source, 5000, 6000).beatCount);
}

static void test_inputs_are_limited() {
  SimulatedFeatures source;
  source.setBpm(10000.0F);
  source.setConfidence(5.0F);
  AudioFeatures features = source.update(0);
  TEST_ASSERT_EQUAL_FLOAT(SimulatedFeatures::kMaxBpm, features.bpm);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, features.bpmConfidence);

  source.setBpm(NAN);
  source.setConfidence(NAN);
  features = source.update(0);
  TEST_ASSERT_EQUAL_FLOAT(SimulatedFeatures::kMaxBpm, features.bpm);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, features.bpmConfidence);

  source.setBpm(-5.0F);
  features = source.update(10000);
  TEST_ASSERT_EQUAL_UINT32(0, features.beatCount);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, features.bpmConfidence);
}

static void test_level_scales_the_bands() {
  SimulatedFeatures loud;
  SimulatedFeatures quiet;
  quiet.setLevel(0.5F);
  quiet.setLevel(NAN);  // ignored
  loud.update(0);
  quiet.update(0);
  const AudioFeatures a = loud.update(100);
  const AudioFeatures b = quiet.update(100);
  TEST_ASSERT_EQUAL_FLOAT(a.level / 2, b.level);
  TEST_ASSERT_EQUAL_FLOAT(a.bass / 2, b.bass);
  quiet.setLevel(0.0F);
  const AudioFeatures none = quiet.update(5000);
  TEST_ASSERT_TRUE(none.silence);
  TEST_ASSERT_EQUAL_UINT32(b.beatCount, none.beatCount);
}

// --- Analysis ---

constexpr uint32_t kRate = 48000;
constexpr size_t kBlock = 512;
constexpr double kTau = 6.283185307179586;

// Processes blocks from a function that returns samples from -1 to 1. Values
// beyond that are cut off, as a converter does.
template <typename Signal>
static AudioFeatures listen(AudioAnalysis& analysis, double seconds, Signal signal,
                            uint32_t rate = kRate) {
  int16_t block[kBlock];
  const auto blocks = static_cast<size_t>(seconds * rate / kBlock);
  for (size_t i = 0; i < blocks * kBlock; ++i) {
    const double value = signal(static_cast<double>(i) / rate) * 32767.0;
    block[i % kBlock] = static_cast<int16_t>(std::fmax(-32768.0, std::fmin(32767.0, value)));
    if (i % kBlock == kBlock - 1) analysis.process(block, kBlock);
  }
  return analysis.features();
}

static auto sine(double hertz, double amplitude) {
  return [=](double time) { return amplitude * std::sin(kTau * hertz * time); };
}

static void test_level_follows_the_loudness() {
  for (const uint32_t rate : {44100U, 48000U}) {
    AudioAnalysis analysis(rate);
    const AudioFeatures full = listen(analysis, 1.0, sine(1000, 1.0), rate);
    TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.0F, full.level);
    TEST_ASSERT_FALSE(full.silence);
    // -20 dB is 20/50 lower.
    TEST_ASSERT_FLOAT_WITHIN(0.01F, 0.6F, listen(analysis, 2.0, sine(1000, 0.1), rate).level);
    // Low bass counts as well.
    TEST_ASSERT_FLOAT_WITHIN(0.03F, 0.6F, listen(analysis, 2.0, sine(50, 0.1), rate).level);
  }
}

static void test_level_stays_in_range_when_overdriven() {
  AudioAnalysis analysis(kRate);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, listen(analysis, 1.0, sine(100, 50.0)).level);
}

static void test_noise_and_offset_are_silence() {
  AudioAnalysis analysis(kRate);
  uint32_t random = 1;
  const auto noise = [&](double) {
    random = random * 1664525U + 1013904223U;
    return 0.1 + (static_cast<double>(random >> 16) / 65536.0 - 0.5) * 0.002;  // about -62 dB
  };
  TEST_ASSERT_TRUE(listen(analysis, 0.1, noise).silence);  // no click at the start
  const AudioFeatures features = listen(analysis, 3.0, noise);
  TEST_ASSERT_TRUE(features.silence);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, features.level);
}

static void test_short_pauses_are_not_silence() {
  AudioAnalysis analysis(kRate);
  const auto nothing = [](double) { return 0.0; };
  TEST_ASSERT_FALSE(listen(analysis, 0.05, sine(440, 0.5)).silence);
  TEST_ASSERT_FALSE(listen(analysis, 1.5, nothing).silence);
  TEST_ASSERT_FALSE(listen(analysis, 0.05, sine(440, 0.5)).silence);
  TEST_ASSERT_FALSE(listen(analysis, 1.5, nothing).silence);
  TEST_ASSERT_TRUE(listen(analysis, 1.0, nothing).silence);
}

static void test_tempo_is_unknown() {
  AudioAnalysis analysis(kRate);
  const AudioFeatures features = listen(analysis, 5.0, [](double time) {
    return std::fmod(time, 0.5) < 0.02 ? std::sin(kTau * 100 * time) : 0.0;  // 120 BPM
  });
  TEST_ASSERT_FALSE(features.silence);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, features.bpmConfidence);
}

static void test_reset_forgets_the_sound() {
  AudioAnalysis analysis(kRate);
  listen(analysis, 0.5, sine(440, 0.5));
  analysis.reset();
  TEST_ASSERT_TRUE(analysis.features().silence);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, analysis.features().level);
  TEST_ASSERT_TRUE(analysis.process(nullptr, 0).silence);
}

static void test_latch_hands_over_the_latest_features() {
  FeatureLatch latch;
  AudioFeatures features;
  features.level = 0.5F;
  latch.write(features);
  AudioFeatures result;
  latch.read(result);
  TEST_ASSERT_EQUAL_FLOAT(0.5F, result.level);
}

static void test_text_is_checked() {
  AudioText text;
  TEST_ASSERT_TRUE(text.set("Line-Eingang \u00fc"));
  TEST_ASSERT_FALSE(text.set(""));
  TEST_ASSERT_FALSE(text.set("a\nb"));
  TEST_ASSERT_FALSE(text.set("\xff"));
  TEST_ASSERT_FALSE(text.set(std::string(129, 'a')));
  TEST_ASSERT_TRUE(text.view() == "Line-Eingang \u00fc");
  TEST_ASSERT_TRUE(text.set(std::string(128, 'a')));
  TEST_ASSERT_EQUAL_size_t(128, text.view().size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_features_default_to_silence);
  RUN_TEST(test_beats_match_the_tempo);
  RUN_TEST(test_first_update_does_not_count_the_time_before);
  RUN_TEST(test_beats_continue_across_the_time_overflow);
  RUN_TEST(test_long_gap_counts_all_beats);
  RUN_TEST(test_bass_is_loudest_on_the_beat);
  RUN_TEST(test_silence_stops_beats_and_levels);
  RUN_TEST(test_inputs_are_limited);
  RUN_TEST(test_level_scales_the_bands);
  RUN_TEST(test_level_follows_the_loudness);
  RUN_TEST(test_level_stays_in_range_when_overdriven);
  RUN_TEST(test_noise_and_offset_are_silence);
  RUN_TEST(test_short_pauses_are_not_silence);
  RUN_TEST(test_tempo_is_unknown);
  RUN_TEST(test_reset_forgets_the_sound);
  RUN_TEST(test_latch_hands_over_the_latest_features);
  RUN_TEST(test_text_is_checked);
  return UNITY_END();
}

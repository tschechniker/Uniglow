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

static void test_finds_the_tempo_of_clicks() {
  const auto clicks = [](double time) {
    return std::fmod(time, 0.5) < 0.02 ? 0.5 * std::sin(kTau * 1000 * time) : 0.0;  // 120 BPM
  };
  for (const uint32_t rate : {44100U, 48000U}) {
    AudioAnalysis analysis(rate);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, listen(analysis, 1.0, clicks, rate).bpm);
    AudioFeatures features = listen(analysis, 10.0, clicks, rate);
    TEST_ASSERT_FLOAT_WITHIN(1.0F, 120.0F, features.bpm);
    TEST_ASSERT_GREATER_THAN_FLOAT(0.9F, features.bpmConfidence);
    const uint32_t beats = features.beatCount;
    features = listen(analysis, 10.0, clicks, rate);
    TEST_ASSERT_UINT32_WITHIN(1, 20, features.beatCount - beats);

    // Silence has no tempo, but the beats are not counted again.
    const AudioFeatures silent = listen(analysis, 3.0, [](double) { return 0.0; }, rate);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, silent.bpm);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, silent.bpmConfidence);
    TEST_ASSERT_TRUE(silent.beatCount >= features.beatCount);
    analysis.reset();
    TEST_ASSERT_EQUAL_UINT32(silent.beatCount, analysis.features().beatCount);
  }
}

// --- Bands ---

static void test_tones_appear_in_their_band() {
  for (const uint32_t rate : {44100U, 48000U}) {
    struct Tone {
      double hertz;
      float AudioFeatures::*band;
    };
    for (const Tone& tone : {Tone{40, &AudioFeatures::bass}, Tone{100, &AudioFeatures::bass},
                             Tone{400, &AudioFeatures::mid}, Tone{1500, &AudioFeatures::mid},
                             Tone{3000, &AudioFeatures::treble},
                             Tone{15000, &AudioFeatures::treble}}) {
      AudioAnalysis analysis(rate);
      const AudioFeatures features = listen(analysis, 3.0, sine(tone.hertz, 0.3), rate);
      for (const auto band : {&AudioFeatures::bass, &AudioFeatures::mid, &AudioFeatures::treble}) {
        if (band == tone.band) {
          TEST_ASSERT_FLOAT_WITHIN(0.05F, 1.0F, features.*band);
        } else {
          TEST_ASSERT_LESS_THAN_FLOAT(0.1F, features.*band);
        }
      }
    }
  }
}

static void test_no_gap_between_the_bands() {
  for (const double hertz : {190.0, 200.0, 210.0, 1980.0, 2000.0, 2020.0}) {
    AudioAnalysis analysis(kRate);
    const AudioFeatures features = listen(analysis, 3.0, sine(hertz, 0.3));
    TEST_ASSERT_GREATER_THAN_FLOAT(
        0.9F, std::fmax(features.bass, std::fmax(features.mid, features.treble)));
  }
}

static void test_sensitivity_follows_the_loudness() {
  AudioAnalysis analysis(kRate);
  const auto music = [](double loudness) {
    return [=](double time) {
      return loudness * (0.6 * std::sin(kTau * 80 * time) + 0.1 * std::sin(kTau * 700 * time) +
                         0.03 * std::sin(kTau * 5000 * time));
    };
  };
  const AudioFeatures loud = listen(analysis, 3.0, music(1.0));
  TEST_ASSERT_GREATER_THAN_FLOAT(0.95F, loud.bass);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.4F, loud.mid);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.4F, loud.treble);
  // A quieter passage looks quieter at first.
  TEST_ASSERT_LESS_THAN_FLOAT(0.6F, listen(analysis, 1.0, music(0.05)).bass);
  const AudioFeatures quiet = listen(analysis, 12.0, music(0.05));
  TEST_ASSERT_FLOAT_WITHIN(0.05F, loud.bass, quiet.bass);
  TEST_ASSERT_FLOAT_WITHIN(0.05F, loud.mid, quiet.mid);
  TEST_ASSERT_FLOAT_WITHIN(0.05F, loud.treble, quiet.treble);
  // The level still tells how loud the source is.
  TEST_ASSERT_GREATER_THAN_FLOAT(quiet.level + 0.4F, loud.level);
}

static void test_bands_ignore_noise_in_silence() {
  AudioAnalysis analysis(kRate);
  listen(analysis, 1.0, sine(100, 0.003));  // the highest sensitivity
  uint32_t random = 1;
  const auto noise = [&](double) {
    random = random * 1664525U + 1013904223U;
    return (static_cast<double>(random >> 16) / 65536.0 - 0.5) * 0.002;
  };
  // Not even before the silence is certain, after the bands have fallen.
  for (const double seconds : {0.5, 60.0}) {
    const AudioFeatures features = listen(analysis, seconds, noise);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, features.bass);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, features.mid);
    TEST_ASSERT_EQUAL_FLOAT(0.0F, features.treble);
  }
}

static void test_bands_stay_in_range_when_overdriven() {
  AudioAnalysis analysis(kRate);
  const AudioFeatures features = listen(analysis, 1.0, sine(100, 50.0));
  for (const float band : {features.bass, features.mid, features.treble}) {
    TEST_ASSERT_TRUE(band >= 0.0F && band <= 1.0F);
  }
  TEST_ASSERT_EQUAL_FLOAT(1.0F, features.bass);
}

static void test_bass_shows_single_beats() {
  AudioAnalysis analysis(kRate);
  const auto beats = [](double time) {
    return std::fmod(time, 0.5) < 0.1 ? 0.5 * std::sin(kTau * 60 * time) : 0.0;
  };
  listen(analysis, 3.0, beats);
  float low = 1.0F;
  float high = 0.0F;
  int16_t block[kBlock];
  for (size_t i = 0; i < kRate / kBlock; ++i) {
    for (size_t k = 0; k < kBlock; ++k) {
      block[k] = static_cast<int16_t>(beats(static_cast<double>(i * kBlock + k) / kRate) * 32767);
    }
    const float bass = analysis.process(block, kBlock).bass;
    low = std::fmin(low, bass);
    high = std::fmax(high, bass);
  }
  TEST_ASSERT_LESS_THAN_FLOAT(0.05F, low);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.9F, high);
}

static void test_block_size_does_not_matter() {
  AudioAnalysis whole(kRate);
  AudioAnalysis pieces(kRate);
  int16_t samples[4096];
  for (size_t i = 0; i < 4096; ++i) {
    samples[i] = static_cast<int16_t>(9000 * std::sin(kTau * 300 * static_cast<double>(i) / kRate));
  }
  whole.process(samples, 4096);
  for (size_t i = 0; i < 4096; i += 7) {
    pieces.process(samples + i, i + 7 <= 4096 ? 7 : 4096 - i);
  }
  TEST_ASSERT_EQUAL_FLOAT(whole.features().mid, pieces.features().mid);
  TEST_ASSERT_EQUAL_FLOAT(whole.features().level, pieces.features().level);
  TEST_ASSERT_GREATER_THAN_FLOAT(0.5F, whole.features().mid);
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
  RUN_TEST(test_finds_the_tempo_of_clicks);
  RUN_TEST(test_tones_appear_in_their_band);
  RUN_TEST(test_no_gap_between_the_bands);
  RUN_TEST(test_sensitivity_follows_the_loudness);
  RUN_TEST(test_bands_ignore_noise_in_silence);
  RUN_TEST(test_bands_stay_in_range_when_overdriven);
  RUN_TEST(test_bass_shows_single_beats);
  RUN_TEST(test_block_size_does_not_matter);
  RUN_TEST(test_reset_forgets_the_sound);
  RUN_TEST(test_latch_hands_over_the_latest_features);
  RUN_TEST(test_text_is_checked);
  return UNITY_END();
}

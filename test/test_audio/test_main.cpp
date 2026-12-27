// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>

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
  return UNITY_END();
}

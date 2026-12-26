// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <limits>

#include "uniglow/reactions.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static AudioFeatures music(float bpm, float confidence = 1.0F) {
  AudioFeatures features;
  features.silence = false;
  features.bpm = bpm;
  features.bpmConfidence = confidence;
  return features;
}

// Runs the rule until the smoothing has settled.
static float settle(TempoSpeedRule& rule, const AudioFeatures& features, bool allowed = true) {
  for (int i = 0; i < 1000; ++i) rule.update(features, 25, allowed);
  return rule.factor();
}

// --- TempoSpeedRule ---

static void test_speed_follows_the_tempo_within_limits() {
  TempoSpeedRule rule;
  TEST_ASSERT_EQUAL_FLOAT(1.0F, rule.factor());
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.0F, settle(rule, music(120)));
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, settle(rule, music(180)));
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 2.0F, settle(rule, music(900)));
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 0.5F, settle(rule, music(10)));
}

static void test_speed_changes_smoothly() {
  TempoSpeedRule rule;
  float last = rule.factor();
  for (int i = 0; i < 200; ++i) {
    const float next = rule.update(music(240), 25, true);
    TEST_ASSERT_TRUE(next >= last);
    TEST_ASSERT_TRUE(next - last < 0.03F);
    last = next;
  }
  TEST_ASSERT_TRUE(last > 1.9F);
}

static void test_speed_after_one_time_constant() {
  TempoSpeedRule rule;
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.632F, rule.update(music(240), 1000, true));
  TempoSpeedRule longStep;
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 2.0F,
                           longStep.update(music(240), std::numeric_limits<uint32_t>::max(), true));
}

static void test_speed_returns_to_base_without_reliable_tempo() {
  TempoSpeedRule rule;
  AudioFeatures silent = music(180);
  silent.silence = true;
  const AudioFeatures unusable[] = {silent, music(180, 0.59F), music(180, NAN), music(0),
                                    music(-10), music(NAN), music(INFINITY)};
  for (const AudioFeatures& features : unusable) {
    settle(rule, music(180));
    TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.0F, settle(rule, features));
  }
}

static void test_speed_rule_can_be_disabled() {
  TempoSpeedRule rule;
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.0F, settle(rule, music(180), false));
  TempoSpeedConfig config;
  config.enabled = false;
  TempoSpeedRule disabled(config);
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.0F, settle(disabled, music(180)));
}

static void test_speed_without_smoothing_and_with_bad_reference() {
  TempoSpeedConfig config;
  config.smoothingMs = 0;
  TempoSpeedRule immediate(config);
  TEST_ASSERT_EQUAL_FLOAT(1.5F, immediate.update(music(180), 0, true));
  config.referenceBpm = 0.0F;
  TempoSpeedRule noReference(config);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, noReference.update(music(180), 25, true));
}

// --- BeatSceneRule ---

static BeatSceneRule makeRule(uint32_t beats, uint32_t minDurationMs) {
  BeatSceneConfig config;
  config.beats = beats;
  config.minDurationMs = minDurationMs;
  return BeatSceneRule(config);
}

// Plays beats every 500 ms and returns the first one that changes the scene.
static int firstChange(BeatSceneRule& rule, uint32_t firstBeat, bool silence = false,
                       bool allowed = true) {
  AudioFeatures features = music(120);
  features.silence = silence;
  features.beatCount = firstBeat;
  rule.update(features, 0, allowed);
  for (int beat = 1; beat <= 100; ++beat) {
    if (rule.update(features, 499, allowed)) return -1;  // not on a beat
    ++features.beatCount;
    if (rule.update(features, 1, allowed)) return beat;
  }
  return 0;
}

static void test_scene_changes_after_the_configured_beats() {
  BeatSceneRule rule = makeRule(8, 1000);
  TEST_ASSERT_EQUAL_INT(8, firstChange(rule, 0));
}

static void test_beat_counter_may_overflow() {
  BeatSceneRule rule = makeRule(8, 1000);
  TEST_ASSERT_EQUAL_INT(8, firstChange(rule, 0U - 3U));
}

static void test_scene_waits_for_the_minimum_duration() {
  BeatSceneRule rule = makeRule(4, 8000);
  TEST_ASSERT_EQUAL_INT(16, firstChange(rule, 0));
  BeatSceneRule tooShort = makeRule(1, 0);  // raised to one second
  TEST_ASSERT_EQUAL_INT(2, firstChange(tooShort, 0));
}

static void test_scene_does_not_change_in_silence_or_when_disabled() {
  BeatSceneRule silent = makeRule(4, 1000);
  TEST_ASSERT_EQUAL_INT(0, firstChange(silent, 0, true));
  BeatSceneRule notAllowed = makeRule(4, 1000);
  TEST_ASSERT_EQUAL_INT(0, firstChange(notAllowed, 0, false, false));
  BeatSceneRule noBeats = makeRule(0, 1000);
  TEST_ASSERT_EQUAL_INT(0, firstChange(noBeats, 0));
  BeatSceneConfig config;
  config.enabled = false;
  BeatSceneRule disabled(config);
  TEST_ASSERT_EQUAL_INT(0, firstChange(disabled, 0));
}

static void test_restart_counts_from_the_beginning() {
  BeatSceneRule rule = makeRule(4, 1000);
  TEST_ASSERT_EQUAL_INT(4, firstChange(rule, 0));
  rule.restart();
  TEST_ASSERT_EQUAL_INT(4, firstChange(rule, 4));
}

static void test_restarted_source_does_not_change_the_scene() {
  BeatSceneRule rule = makeRule(4, 1000);
  AudioFeatures features = music(120);
  features.beatCount = 100;
  rule.update(features, 5000, true);
  features.beatCount = 0;
  TEST_ASSERT_FALSE(rule.update(features, 5000, true));
}

static void test_first_update_does_not_count_earlier_beats() {
  BeatSceneRule rule = makeRule(4, 1000);
  AudioFeatures features = music(120);
  features.beatCount = 1000;
  TEST_ASSERT_FALSE(rule.update(features, 5000, true));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_speed_follows_the_tempo_within_limits);
  RUN_TEST(test_speed_changes_smoothly);
  RUN_TEST(test_speed_after_one_time_constant);
  RUN_TEST(test_speed_returns_to_base_without_reliable_tempo);
  RUN_TEST(test_speed_rule_can_be_disabled);
  RUN_TEST(test_speed_without_smoothing_and_with_bad_reference);
  RUN_TEST(test_scene_changes_after_the_configured_beats);
  RUN_TEST(test_beat_counter_may_overflow);
  RUN_TEST(test_scene_waits_for_the_minimum_duration);
  RUN_TEST(test_scene_does_not_change_in_silence_or_when_disabled);
  RUN_TEST(test_restart_counts_from_the_beginning);
  RUN_TEST(test_restarted_source_does_not_change_the_scene);
  RUN_TEST(test_first_update_does_not_count_earlier_beats);
  return UNITY_END();
}

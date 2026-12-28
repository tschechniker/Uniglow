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
static float settle(TempoSpeedRule& rule, const AudioFeatures& features) {
  for (int i = 0; i < 1000; ++i) rule.update(features, 25);
  return rule.factor();
}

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
    const float next = rule.update(music(240), 25);
    TEST_ASSERT_TRUE(next >= last);
    TEST_ASSERT_TRUE(next - last < 0.03F);
    last = next;
  }
  TEST_ASSERT_TRUE(last > 1.9F);
}

static void test_speed_after_one_time_constant() {
  TempoSpeedRule rule;
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.632F, rule.update(music(240), 1000));
  TempoSpeedRule longStep;
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 2.0F,
                           longStep.update(music(240), std::numeric_limits<uint32_t>::max()));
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
  TempoSpeedConfig config;
  config.enabled = false;
  TempoSpeedRule disabled(config);
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.0F, settle(disabled, music(180)));
}

static void test_speed_without_smoothing_and_with_bad_reference() {
  TempoSpeedConfig config;
  config.smoothingMs = 0;
  TempoSpeedRule immediate(config);
  TEST_ASSERT_EQUAL_FLOAT(1.5F, immediate.update(music(180), 0));
  config.referenceBpm = 0.0F;
  TempoSpeedRule noReference(config);
  TEST_ASSERT_EQUAL_FLOAT(1.0F, noReference.update(music(180), 25));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_speed_follows_the_tempo_within_limits);
  RUN_TEST(test_speed_changes_smoothly);
  RUN_TEST(test_speed_after_one_time_constant);
  RUN_TEST(test_speed_returns_to_base_without_reliable_tempo);
  RUN_TEST(test_speed_rule_can_be_disabled);
  RUN_TEST(test_speed_without_smoothing_and_with_bad_reference);
  return UNITY_END();
}

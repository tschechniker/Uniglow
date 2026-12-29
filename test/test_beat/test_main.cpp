// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <initializer_list>
#include <limits>

#include "uniglow/beat.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static constexpr float kNoLimit = std::numeric_limits<float>::infinity();

static double beatsOf(const BeatClock& clock) {
  return static_cast<double>(clock.time().position) / static_cast<double>(BeatTime::kBeat);
}

// Distance to the beat of the music, -0.5..0.5.
static float errorOf(const BeatClock& clock, const AudioFeatures& features) {
  const auto phase = static_cast<float>(std::fmod(beatsOf(clock), 1.0));
  const float error = phase - features.beatPhase;
  return error - std::round(error);
}

static Tempo tempoOf(const AudioFeatures& features) {
  return {features.bpm, features.beatPhase, true};
}

static BeatTime at(double beats, float bpm = 120.0F) {
  return {static_cast<uint64_t>(beats * static_cast<double>(BeatTime::kBeat)), bpm};
}

static void test_clock_counts_the_beats_of_the_music() {
  for (const float bpm : {40.0F, 97.3F, 120.0F, 240.0F}) {
    SimulatedFeatures source;
    source.setBpm(bpm);
    BeatClock clock;
    clock.update(tempoOf(source.update(0)), 0, 120.0F);
    for (uint32_t now = 25; now <= 60000; now += 25) {
      clock.update(tempoOf(source.update(now)), 25, 120.0F);
    }
    TEST_ASSERT_TRUE(clock.followsMusic());
    TEST_ASSERT_FLOAT_WITHIN(0.02F, bpm, static_cast<float>(beatsOf(clock)));
  }
}

static void test_clock_finds_the_beat_without_a_jump() {
  SimulatedFeatures source;
  AudioFeatures features = source.update(0);
  features = source.update(200);  // the music is 0.4 beats ahead
  BeatClock clock;
  uint64_t last = 0;
  for (uint32_t now = 225; now <= 5000; now += 25) {
    if (now == 2500) source.setBpm(170.0F);
    features = source.update(now);
    clock.update(tempoOf(features), 25, 120.0F);
    const uint64_t step = clock.time().position - last;
    last = clock.time().position;
    const double normal = 25.0 * static_cast<double>(features.bpm) / 60000.0;
    const double moved = static_cast<double>(step) / static_cast<double>(BeatTime::kBeat);
    TEST_ASSERT_TRUE(moved > normal * 0.87 && moved < normal * 1.13);
  }
  TEST_ASSERT_FLOAT_WITHIN(0.02F, 0.0F, errorOf(clock, features));
}

static void test_clock_uses_the_idle_tempo_without_a_tempo() {
  BeatClock clock;
  clock.update({}, 1000, 90.0F);
  TEST_ASSERT_FALSE(clock.followsMusic());
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, static_cast<float>(beatsOf(clock)));
  clock.update({}, 1000, 0.0F);  // stopped
  clock.update({}, 1000, NAN);
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 1.5F, static_cast<float>(beatsOf(clock)));
}

static void test_clock_runs_freely_while_the_beat_is_uncertain() {
  BeatClock clock;
  // The phase is old, so it must not pull the clock back.
  for (int i = 0; i < 400; ++i) clock.update({150.0F, 0.0F, false}, 25, 120.0F);
  TEST_ASSERT_TRUE(clock.followsMusic());
  TEST_ASSERT_FLOAT_WITHIN(0.001F, 25.0F, static_cast<float>(beatsOf(clock)));
}

static void test_memory_keeps_the_last_certain_tempo() {
  AudioFeatures features;
  features.silence = false;
  features.bpm = 128.0F;
  features.beatPhase = 0.25F;
  features.bpmConfidence = 0.59F;
  TempoMemory memory;
  TEST_ASSERT_FALSE(memory.update(features, 0.6F).exists());  // nothing to keep yet
  features.bpmConfidence = 0.6F;
  TEST_ASSERT_TRUE(memory.update(features, 0.6F).isCertain);
  TEST_ASSERT_EQUAL_FLOAT(128.0F, memory.tempo().bpm);
  TEST_ASSERT_EQUAL_FLOAT(0.25F, memory.tempo().phase);

  constexpr float kInfinity = std::numeric_limits<float>::infinity();
  constexpr float kUncertain[][2] = {{90, 0.59F}, {90, 0},        {0, 0},  {0, 1},
                                     {-10, 1},    {kInfinity, 1}, {NAN, 1}, {90, NAN}};
  for (const auto& [bpm, confidence] : kUncertain) {
    features.bpm = bpm;
    features.bpmConfidence = confidence;
    TEST_ASSERT_FALSE(memory.update(features, 0.6F).isCertain);
    TEST_ASSERT_EQUAL_FLOAT(128.0F, memory.tempo().bpm);
  }

  features.bpm = 90.0F;
  features.bpmConfidence = 1.0F;
  TEST_ASSERT_EQUAL_FLOAT(90.0F, memory.update(features, 0.6F).bpm);
}

static void test_memory_forgets_the_tempo_in_silence() {
  AudioFeatures features;
  features.silence = false;
  features.bpm = 128.0F;
  features.bpmConfidence = 1.0F;
  TempoMemory memory;
  memory.update(features, 0.6F);
  TEST_ASSERT_FALSE(memory.update({}, 0.6F).exists());
  features.bpmConfidence = 0.0F;
  TEST_ASSERT_FALSE(memory.update(features, 0.6F).exists());  // still forgotten
}

static void test_cycle_ends_its_steps_on_beats() {
  BeatCycle cycle;
  cycle.start(at(10.75));  // begins with beat 10
  cycle.advance(at(10.75), 2, 4, kNoLimit);
  TEST_ASSERT_EQUAL_HEX32(0x18000000U, cycle.value());
  cycle.advance(at(12.0), 2, 4, kNoLimit);
  TEST_ASSERT_EQUAL_HEX32(0x40000000U, cycle.value());
  cycle.advance(at(17.0), 2, 4, kNoLimit);  // skips two steps
  TEST_ASSERT_EQUAL_HEX32(0xE0000000U, cycle.value());
  cycle.advance(at(18.0), 2, 4, kNoLimit);
  TEST_ASSERT_EQUAL_HEX32(0U, cycle.value());
}

static void test_cycle_stretches_steps_that_are_too_fast() {
  BeatCycle cycle;
  cycle.start(at(0.0, 60.0F));
  cycle.advance(at(0.5, 60.0F), 1, 2, 2.0F);
  TEST_ASSERT_EQUAL_HEX32(0x40000000U, cycle.value());
  // The tempo rises: the running step ends as planned, the next takes two beats.
  cycle.advance(at(0.75, 180.0F), 1, 2, 2.0F);
  TEST_ASSERT_EQUAL_HEX32(0x60000000U, cycle.value());
  cycle.advance(at(1.0, 180.0F), 1, 2, 2.0F);
  TEST_ASSERT_EQUAL_HEX32(0x80000000U, cycle.value());
  cycle.advance(at(2.0, 180.0F), 1, 2, 2.0F);
  TEST_ASSERT_EQUAL_HEX32(0xC0000000U, cycle.value());
  cycle.advance(at(3.0, 180.0F), 1, 2, 2.0F);
  TEST_ASSERT_EQUAL_HEX32(0U, cycle.value());
}

static void test_cycle_survives_extreme_input() {
  BeatCycle cycle;
  cycle.start({});
  cycle.advance(at(1.0), 0, 0, 1.0F);
  cycle.advance(at(1.0), 1, 0, 1.0F);
  cycle.advance(at(1.0), 1, 1, 0.0F);  // no step is slow enough
  cycle.advance({std::numeric_limits<uint64_t>::max(), 300.0F}, 256, 4, NAN);
  cycle.advance({std::numeric_limits<uint64_t>::max(), 300.0F}, 1, 1, 6.0F);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_clock_counts_the_beats_of_the_music);
  RUN_TEST(test_clock_finds_the_beat_without_a_jump);
  RUN_TEST(test_clock_uses_the_idle_tempo_without_a_tempo);
  RUN_TEST(test_clock_runs_freely_while_the_beat_is_uncertain);
  RUN_TEST(test_memory_keeps_the_last_certain_tempo);
  RUN_TEST(test_memory_forgets_the_tempo_in_silence);
  RUN_TEST(test_cycle_ends_its_steps_on_beats);
  RUN_TEST(test_cycle_stretches_steps_that_are_too_fast);
  RUN_TEST(test_cycle_survives_extreme_input);
  return UNITY_END();
}

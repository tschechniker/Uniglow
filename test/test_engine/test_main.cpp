// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <cstdlib>
#include <new>

#include "uniglow/engine.h"

using namespace uniglow;

// Counts heap allocations, which are forbidden while rendering. Not inlined, so
// that the compiler does not see free() next to operator new.
static int allocations = 0;
__attribute__((noinline)) void* operator new(size_t size) {
  ++allocations;
  if (void* memory = std::malloc(size)) return memory;
  throw std::bad_alloc();
}
__attribute__((noinline)) void operator delete(void* memory) noexcept { std::free(memory); }
__attribute__((noinline)) void operator delete(void* memory, size_t) noexcept { std::free(memory); }

void setUp() {}
void tearDown() {}

static const FixtureProfile kMovingHead = [] {
  FixtureProfile profile;
  profile.footprint = 5;
  profile.mappingCount = 3;
  profile.mappings[0] = {Capability::Dimmer, 0};
  profile.mappings[1] = {Capability::Pan, 1, 2};
  profile.mappings[2] = {Capability::Tilt, 3, 4};
  return profile;
}();

struct Fixture {
  Patch patch;
  Scene scenes[3];
  EngineConfig config;

  Fixture() {
    patch.add(kMovingHead, *DmxAddress::fromNumber(508));  // 508..512
    for (int i = 0; i < 3; ++i) {
      Scene& scene = scenes[i];
      scene.assignmentCount = 1;
      scene.assignments[0].base.set(Capability::Dimmer, static_cast<uint16_t>((i + 1) * 0x4000));
      scene.assignments[0].movement = 0;
      scene.movementCount = 1;
      scene.fadeMs = 1000;
    }
    config.beatScene.beats = 8;
    config.beatScene.minDurationMs = 2000;
  }
};

static uint8_t dimmer(const Engine& engine) { return engine.universe().get(507); }
static int pan(const Engine& engine) {
  return engine.universe().get(508) << 8 | engine.universe().get(509);
}

static void test_engine_is_dark_without_a_scene() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.update(0, AudioFeatures());
  engine.update(1000, AudioFeatures());
  TEST_ASSERT_NULL(engine.scene());
  TEST_ASSERT_EQUAL_size_t(Engine::kNoScene, engine.sceneIndex());
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
}

static void test_engine_rejects_unknown_and_invalid_scenes() {
  Fixture f;
  f.scenes[1].assignments[0].fixture = 7;
  Engine engine(f.patch, f.scenes, 3, f.config);
  TEST_ASSERT_FALSE(engine.selectScene(3));
  TEST_ASSERT_FALSE(engine.selectScene(1));
  TEST_ASSERT_NULL(engine.scene());
  TEST_ASSERT_TRUE(engine.selectScene(2));
  TEST_ASSERT_EQUAL_PTR(&f.scenes[2], engine.scene());
  Engine empty(f.patch, nullptr, 0);
  TEST_ASSERT_FALSE(empty.selectScene(0));
  empty.update(0, AudioFeatures());
}

static void test_engine_fades_to_the_selected_scene() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  engine.update(5000, AudioFeatures());  // the first update sets the start time
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  engine.update(5500, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x20, dimmer(engine));
  TEST_ASSERT_TRUE(engine.isFading());
  TEST_ASSERT_TRUE(engine.selectScene(0));  // must not restart the fade
  engine.update(6000, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  TEST_ASSERT_FALSE(engine.isFading());
}

static void test_engine_changes_scenes_on_beats() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;  // 120 BPM: eight beats take four seconds
  engine.selectScene(0);
  uint32_t now = 0;
  const auto runTo = [&](uint32_t end) {
    for (; now <= end; now += 25) engine.update(now, source.update(now));
  };
  runTo(3975);
  TEST_ASSERT_EQUAL_PTR(&f.scenes[0], engine.scene());
  runTo(4000);
  TEST_ASSERT_EQUAL_PTR(&f.scenes[1], engine.scene());
  runTo(8000);
  TEST_ASSERT_EQUAL_PTR(&f.scenes[2], engine.scene());
  runTo(12000);
  TEST_ASSERT_EQUAL_PTR(&f.scenes[0], engine.scene());
}

static void test_scene_can_opt_out_of_both_rules() {
  Fixture f;
  f.scenes[0].changesOnBeats = false;
  f.scenes[0].followsTempo = false;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  source.setBpm(200.0F);
  engine.selectScene(0);
  for (uint32_t now = 0; now < 30000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_EQUAL_PTR(&f.scenes[0], engine.scene());
  TEST_ASSERT_EQUAL_FLOAT(1.0F, engine.speed());
}

static void test_music_skips_invalid_scenes() {
  Fixture f;
  f.scenes[1].assignments[0].fixture = 7;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  engine.selectScene(0);
  for (uint32_t now = 0; now <= 4000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_EQUAL_PTR(&f.scenes[2], engine.scene());
}

static void test_base_speed_and_tempo_are_combined() {
  Fixture f;
  f.scenes[0].changesOnBeats = false;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  source.setBpm(180.0F);
  engine.selectScene(0);
  engine.setBaseSpeed(2.0F);
  for (uint32_t now = 0; now < 20000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 3.0F, engine.speed());

  engine.setBaseSpeed(NAN);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 3.0F, engine.speed());
  engine.setBaseSpeed(100.0F);
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 6.0F, engine.speed());
  engine.setBaseSpeed(-1.0F);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, engine.speed());
}

static void test_movement_continues_across_the_time_overflow() {
  Fixture f;
  f.scenes[0].changesOnBeats = false;
  Engine wrapping(f.patch, f.scenes, 3, f.config);
  Engine reference(f.patch, f.scenes, 3, f.config);
  wrapping.selectScene(0);
  reference.selectScene(0);
  for (uint32_t i = 0; i < 400; ++i) {
    wrapping.update(0U - 5000U + i * 25U, AudioFeatures());
    reference.update(i * 25U, AudioFeatures());
    TEST_ASSERT_EQUAL_MEMORY(reference.universe().data(), wrapping.universe().data(),
                             kUniverseSize);
  }
}

static void test_movement_does_not_jump_while_music_and_speed_change() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  engine.selectScene(0);
  engine.update(0, source.update(0));
  int last = pan(engine);
  for (uint32_t frame = 1; frame < 8000; ++frame) {
    if (frame % 100 == 0) engine.setBaseSpeed(static_cast<float>(frame / 100 % 5));
    if (frame % 170 == 0) source.setBpm(static_cast<float>(60 + frame % 140));
    if (frame % 900 == 0) source.setSilence(frame % 1800 == 0);
    engine.update(frame * 25, source.update(frame * 25));
    // Radius 8192, up to 0.8 cycles/s: 1030 per frame. The fade adds up to 410.
    TEST_ASSERT_INT_WITHIN(1450, last, pan(engine));
    last = pan(engine);
  }
}

static void test_master_scales_the_brightness_only() {
  Fixture f;
  f.scenes[0].fadeMs = 0;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  engine.update(0, AudioFeatures());
  const int position = pan(engine);
  engine.setMaster(0.5F);
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x20, dimmer(engine));
  TEST_ASSERT_EQUAL_HEX16(0x2000, engine.states()[0].get(Capability::Dimmer));
  TEST_ASSERT_EQUAL_INT(position, pan(engine));
  engine.setMaster(NAN);  // ignored
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x20, dimmer(engine));
  engine.setMaster(7.0F);
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
}

static void test_blackout_is_immediate_and_keeps_moving() {
  Fixture f;
  FixtureProfile wheel;  // no dimmer: only the shutter can stop the light
  wheel.footprint = 2;
  wheel.mappingCount = 2;
  wheel.mappings[0] = {Capability::Shutter, 0};
  wheel.mappings[1] = {Capability::Gobo, 1};
  FixtureProfile rgb;
  rgb.footprint = 1;
  rgb.mappingCount = 1;
  rgb.mappings[0] = {Capability::Red, 0};
  f.patch.add(wheel, *DmxAddress::fromNumber(1));
  f.patch.add(rgb, *DmxAddress::fromNumber(3));
  Scene& scene = f.scenes[0];
  scene.fadeMs = 0;
  scene.assignmentCount = 3;
  scene.assignments[1].fixture = 1;
  scene.assignments[1].base.set(Capability::Gobo, 40);
  scene.assignments[2].fixture = 2;
  scene.assignments[2].base.set(Capability::Dimmer, kFullValue).set(Capability::Red, kFullValue);
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(0));
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(2));

  engine.setBlackout(true);
  engine.update(25, AudioFeatures());
  const int position = pan(engine);
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(0));
  TEST_ASSERT_EQUAL_UINT8(40, engine.universe().get(1));
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(2));
  engine.update(1000, AudioFeatures());
  TEST_ASSERT_NOT_EQUAL(position, pan(engine));

  engine.setBlackout(false);
  engine.update(1025, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(0));

  engine.setMaster(0.0F);  // dark as well, even without a dimmer channel
  engine.update(1050, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(0));
}

// While someone edits the scenes, the engine must neither read them nor stop.
static void test_scene_change_waits_until_scenes_are_available() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  engine.selectScene(0);
  uint32_t now = 0;
  for (; now <= 4500; now += 25) engine.update(now, source.update(now), false);
  TEST_ASSERT_EQUAL_size_t(0, engine.sceneIndex());
  engine.update(now, source.update(now), true);
  TEST_ASSERT_EQUAL_size_t(1, engine.sceneIndex());
}

static void test_removed_scenes() {
  Fixture f;
  f.config.beatScene.enabled = false;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(2);
  engine.update(0, AudioFeatures());
  engine.update(1000, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0xC0, dimmer(engine));

  // Another scene was removed: the active one continues with a new index.
  engine.setScenes(f.scenes + 1, 2, 1);
  engine.update(1025, AudioFeatures());
  TEST_ASSERT_EQUAL_size_t(1, engine.sceneIndex());
  TEST_ASSERT_EQUAL_HEX8(0xC0, dimmer(engine));
  TEST_ASSERT_FALSE(engine.isFading());

  // The active scene was removed: fade out without a jump.
  engine.setScenes(f.scenes, 0, Engine::kNoScene);
  engine.update(1050, AudioFeatures());
  TEST_ASSERT_EQUAL_size_t(Engine::kNoScene, engine.sceneIndex());
  TEST_ASSERT_UINT8_WITHIN(4, 0xC0, dimmer(engine));
  engine.update(5000, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
}

static void test_edited_scene_does_not_jump() {
  Fixture f;
  f.scenes[0].changesOnBeats = false;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  uint32_t now = 0;
  for (; now <= 3000; now += 25) engine.update(now, AudioFeatures());
  const int before = pan(engine);
  f.scenes[0].assignments[0].base.set(Capability::Dimmer, 0xF000);
  engine.refreshScene();
  engine.update(now, AudioFeatures());
  TEST_ASSERT_INT_WITHIN(300, before, pan(engine));
  TEST_ASSERT_UINT8_WITHIN(16, 0x40, dimmer(engine));
  Engine reference(f.patch, f.scenes, 3, f.config);
  reference.selectScene(0);
  for (uint32_t t = 0; t <= 4000; t += 25) reference.update(t, AudioFeatures());
  for (now += 25; now <= 4000; now += 25) engine.update(now, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0xF0, dimmer(engine));
  TEST_ASSERT_INT_WITHIN(2, pan(reference), pan(engine));  // the effect was not restarted
}

static void test_moved_fixture_leaves_no_values_behind() {
  Fixture f;
  f.scenes[0].fadeMs = 0;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  f.patch.set(0, kMovingHead, *DmxAddress::fromNumber(1));
  engine.update(25, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  TEST_ASSERT_EQUAL_HEX8(0x40, engine.universe().get(0));
}

static void test_config_can_change() {
  Fixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  engine.selectScene(0);
  f.config.beatScene.enabled = false;
  engine.setConfig(f.config);
  uint32_t now = 0;
  for (; now < 10000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_EQUAL_size_t(0, engine.sceneIndex());
  f.config.beatScene.enabled = true;
  engine.setConfig(f.config);
  for (; now < 11000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_EQUAL_size_t(1, engine.sceneIndex());
}

// One fixture that shows a gradient from black to red and back.
struct BeatFixture : Fixture {
  SimulatedFeatures source;
  uint32_t now = 0;

  BeatFixture() {
    config.beatScene.enabled = false;
    for (Scene& scene : scenes) {
      scene.fadeMs = 0;
      scene.gradientCount = 1;
      scene.gradients[0].colorCount = 2;
      scene.gradients[0].colors[1].red = kFullValue;
      scene.gradients[0].beatsPerColor = 1;
      scene.assignments[0].gradient = 0;
      scene.movements[0].beatsPerCycle = 4;
    }
  }
  void run(Engine& engine, uint32_t durationMs) {
    for (const uint32_t end = now + durationMs; now != end; now += 5) {
      engine.update(now, source.update(now));
    }
  }
};

static int red(const Engine& engine) { return engine.states()[0].get(Capability::Red); }

static void test_colors_are_reached_on_the_beat_at_any_tempo() {
  BeatFixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  for (const float bpm : {120.0F, 75.0F, 180.0F, 240.0F}) {
    f.source.setBpm(bpm);
    f.run(engine, 5000);  // time to find the beat
    int beats = 0;
    bool wasRed = false;
    AudioFeatures features = f.source.update(f.now);
    for (uint32_t beat = features.beatCount; beats < 8; f.now += 5) {
      features = f.source.update(f.now);
      engine.update(f.now, features);
      if (features.beatCount == beat) continue;
      beat = features.beatCount;
      const bool isRed = red(engine) > kFullValue / 2;
      TEST_ASSERT_INT_WITHIN(4000, isRed ? kFullValue : 0, red(engine));
      if (beats++ > 0) TEST_ASSERT_TRUE(isRed != wasRed);
      wasRed = isRed;
    }
  }
}

static void test_movement_takes_the_chosen_number_of_beats() {
  for (const float bpm : {60.0F, 120.0F, 240.0F}) {
    BeatFixture f;
    f.source.setBpm(bpm);
    Engine engine(f.patch, f.scenes, 3, f.config);
    engine.setBaseSpeed(3.0F);  // does not matter with a clear tempo
    engine.selectScene(0);
    const auto roundMs = static_cast<uint32_t>(4.0F * 60000.0F / bpm);
    f.run(engine, roundMs / 2 + 5);
    TEST_ASSERT_INT_WITHIN(100, 32768 - 8192, pan(engine));
    f.run(engine, roundMs / 2);
    TEST_ASSERT_INT_WITHIN(100, 32768 + 8192, pan(engine));
  }
}

static void test_effects_on_beats_continue_in_silence() {
  BeatFixture f;
  f.source.setSilence(true);
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.setBaseSpeed(2.0F);  // 2 * 120 BPM: a round takes one second
  engine.selectScene(0);
  f.run(engine, 505);
  TEST_ASSERT_INT_WITHIN(200, 32768 - 8192, pan(engine));
}

static void test_effects_on_beats_do_not_jump() {
  BeatFixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  f.run(engine, 5);
  int lastPan = pan(engine);
  int lastRed = red(engine);
  for (uint32_t frame = 1; frame < 40000; ++frame) {
    if (frame % 370 == 0) f.source.setBpm(static_cast<float>(60 + frame % 180));
    if (frame % 2900 == 0) f.source.setSilence(frame % 5800 == 0);
    f.run(engine, 5);
    // At most 240 BPM and 12.5 % for catching up: 0.0225 beats per frame.
    TEST_ASSERT_INT_WITHIN(300, lastPan, pan(engine));
    TEST_ASSERT_INT_WITHIN(1500, lastRed, red(engine));
    lastPan = pan(engine);
    lastRed = red(engine);
  }
}

static void test_flash_limit_applies_to_beats() {
  BeatFixture f;
  f.config.maxFlashHz = 0.5F;  // one color change per second
  f.source.setBpm(240.0F);
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  int changes = 0;
  bool wasRed = false;
  for (int i = 0; i < 20000 / 5; ++i) {
    f.run(engine, 5);
    const bool isRed = red(engine) > kFullValue / 2;
    if (isRed != wasRed) ++changes;
    wasRed = isRed;
  }
  TEST_ASSERT_INT_WITHIN(5, 15, changes);  // at most 20, but not stopped
}

static void test_fade_in_beats_ends_on_a_beat() {
  BeatFixture f;
  f.scenes[1].fadeBeats = 2;
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.selectScene(0);
  for (const uint32_t offset : {100U, 400U}) {  // 0.2 and 0.8 beats
    engine.selectScene(0);
    f.run(engine, (500 - f.now % 500) % 500 + offset + 5000);
    engine.selectScene(1);
    TEST_ASSERT_TRUE(engine.isFading());
    while (engine.isFading()) f.run(engine, 5);
    const uint32_t beatError = (f.now + 250) % 500;
    TEST_ASSERT_UINT32_WITHIN(25, 250, beatError);
  }
}

static void test_fade_in_beats_ends_without_music() {
  BeatFixture f;
  f.scenes[0].fadeBeats = 2;
  f.source.setSilence(true);
  Engine engine(f.patch, f.scenes, 3, f.config);
  engine.setBaseSpeed(0.0F);
  engine.selectScene(0);
  f.run(engine, 900);
  TEST_ASSERT_TRUE(engine.isFading());
  f.run(engine, 200);
  TEST_ASSERT_FALSE(engine.isFading());
}

static void test_update_does_not_allocate() {
  BeatFixture f;
  Engine engine(f.patch, f.scenes, 3, f.config);
  SimulatedFeatures source;
  engine.selectScene(0);
  ::operator delete(::operator new(1));
  TEST_ASSERT_GREATER_THAN_INT(0, allocations);  // the counter works
  const int before = allocations;
  for (uint32_t now = 0; now < 20000; now += 25) engine.update(now, source.update(now));
  engine.refreshScene();
  engine.selectScene(1);
  TEST_ASSERT_EQUAL_INT(before, allocations);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_engine_is_dark_without_a_scene);
  RUN_TEST(test_engine_rejects_unknown_and_invalid_scenes);
  RUN_TEST(test_engine_fades_to_the_selected_scene);
  RUN_TEST(test_engine_changes_scenes_on_beats);
  RUN_TEST(test_scene_can_opt_out_of_both_rules);
  RUN_TEST(test_music_skips_invalid_scenes);
  RUN_TEST(test_base_speed_and_tempo_are_combined);
  RUN_TEST(test_movement_continues_across_the_time_overflow);
  RUN_TEST(test_movement_does_not_jump_while_music_and_speed_change);
  RUN_TEST(test_master_scales_the_brightness_only);
  RUN_TEST(test_blackout_is_immediate_and_keeps_moving);
  RUN_TEST(test_scene_change_waits_until_scenes_are_available);
  RUN_TEST(test_removed_scenes);
  RUN_TEST(test_edited_scene_does_not_jump);
  RUN_TEST(test_moved_fixture_leaves_no_values_behind);
  RUN_TEST(test_config_can_change);
  RUN_TEST(test_colors_are_reached_on_the_beat_at_any_tempo);
  RUN_TEST(test_movement_takes_the_chosen_number_of_beats);
  RUN_TEST(test_effects_on_beats_continue_in_silence);
  RUN_TEST(test_effects_on_beats_do_not_jump);
  RUN_TEST(test_flash_limit_applies_to_beats);
  RUN_TEST(test_fade_in_beats_ends_on_a_beat);
  RUN_TEST(test_fade_in_beats_ends_without_music);
  RUN_TEST(test_update_does_not_allocate);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

#include "uniglow/scenes.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr float kFlashHz = 3.0F;

static Scene staticScene(uint16_t dimmer, uint16_t gobo = 0) {
  Scene scene;
  scene.assignmentCount = 1;
  scene.assignments[0].base.set(Capability::Dimmer, dimmer).set(Capability::Gobo, gobo);
  return scene;
}

static Scene movingScene(float cyclesPerSecond) {
  Scene scene = staticScene(kFullValue);
  scene.movementCount = 1;
  scene.movements[0].cyclesPerSecond = cyclesPerSecond;
  scene.assignments[0].movement = 0;
  scene.gradientCount = 1;
  scene.gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 65535, 0}};
  scene.gradients[0].colorCount = 2;
  scene.gradients[0].cyclesPerSecond = cyclesPerSecond;
  scene.assignments[0].gradient = 0;
  return scene;
}

static void startWithFade(SceneMixer& mixer, Scene scene, uint32_t fadeMs) {
  scene.fadeMs = fadeMs;
  mixer.start(scene);
}

static uint16_t value(const SceneMixer& mixer, Capability capability) {
  return mixer.states()[0].get(capability);
}

static void test_scene_validation() {
  const Scene valid = movingScene(1.0F);
  TEST_ASSERT_TRUE(valid.isValid(1));
  TEST_ASSERT_TRUE(Scene().isValid(0));
  TEST_ASSERT_FALSE(valid.isValid(0));  // unknown fixture

  Scene scene = valid;
  scene.assignments[0].gradient = 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.assignments[0].movement = -2;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.gradients[0].colorCount = 0;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.movements[0].cyclesPerSecond = NAN;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.assignmentCount = 2;  // the same fixture twice
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.assignmentCount = kMaxFixtures + 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.gradientCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = valid;
  scene.movementCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
}

static void test_player_combines_base_values_and_effects() {
  const Scene scene = movingScene(1.0F);
  ScenePlayer player;
  FixtureStates states;
  player.render(states);  // nothing started yet
  TEST_ASSERT_EQUAL_UINT16(0, states[0].get(Capability::Dimmer));

  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  player.render(states);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, states[0].get(Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(0, states[0].get(Capability::Red));
  TEST_ASSERT_EQUAL_UINT16(65535, states[0].get(Capability::Green));
  TEST_ASSERT_UINT16_WITHIN(1, 32768 - 8192, states[0].get(Capability::Pan));
  TEST_ASSERT_EQUAL_UINT16(0, states[1].get(Capability::Dimmer));  // not assigned
}

static void test_player_applies_speed_and_offsets() {
  Scene scene = movingScene(1.0F);
  scene.assignmentCount = 2;
  scene.assignments[1] = scene.assignments[0];
  scene.assignments[1].fixture = 1;
  scene.assignments[1].gradientOffset = 0x80000000U;
  scene.assignments[1].movementOffset = 0x80000000U;
  ScenePlayer player;
  FixtureStates states;
  player.start(scene);
  player.advance(250, 2.0F, kFlashHz);  // half a cycle
  player.render(states);
  TEST_ASSERT_EQUAL_UINT16(65535, states[0].get(Capability::Green));
  TEST_ASSERT_EQUAL_UINT16(65535, states[1].get(Capability::Red));
  TEST_ASSERT_UINT16_WITHIN(1, 32768 + 8192, states[1].get(Capability::Pan));
}

static void test_player_limits_flashes() {
  const Scene scene = movingScene(1.0F);
  ScenePlayer player;
  FixtureStates states;
  player.start(scene);
  player.advance(500, 100.0F, 1.0F);  // limited to 1 Hz: half a cycle
  player.render(states);
  TEST_ASSERT_EQUAL_UINT16(65535, states[0].get(Capability::Green));
}

static void test_first_scene_fades_in_from_dark() {
  const Scene scene = staticScene(60000);
  SceneMixer mixer;
  startWithFade(mixer, scene, 1000);
  TEST_ASSERT_TRUE(mixer.isFading());
  TEST_ASSERT_EQUAL_UINT16(0, value(mixer, Capability::Dimmer));
  mixer.advance(500, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(30000, value(mixer, Capability::Dimmer));
  mixer.advance(500, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(60000, value(mixer, Capability::Dimmer));
  TEST_ASSERT_FALSE(mixer.isFading());
}

static void test_scene_without_fade_starts_at_once() {
  const Scene scene = staticScene(60000);
  SceneMixer mixer;
  startWithFade(mixer, scene, 0);
  TEST_ASSERT_FALSE(mixer.isFading());
  TEST_ASSERT_EQUAL_UINT16(60000, value(mixer, Capability::Dimmer));
}

static void test_discrete_values_switch_in_the_middle() {
  const Scene a = staticScene(0, 10);
  const Scene b = staticScene(0, 200);
  SceneMixer mixer;
  startWithFade(mixer, a, 0);
  startWithFade(mixer, b, 1000);
  mixer.advance(499, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(10, value(mixer, Capability::Gobo));
  mixer.advance(1, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(200, value(mixer, Capability::Gobo));
}

static void test_fade_covers_the_full_16_bit_range() {
  const Scene a = staticScene(65535);
  const Scene b = staticScene(0);
  SceneMixer mixer;
  startWithFade(mixer, a, 0);
  startWithFade(mixer, b, 1000);
  mixer.advance(250, 1.0F, kFlashHz);
  TEST_ASSERT_UINT16_WITHIN(1, 49151, value(mixer, Capability::Dimmer));
  mixer.advance(std::numeric_limits<uint32_t>::max(), 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(0, value(mixer, Capability::Dimmer));
  TEST_ASSERT_FALSE(mixer.isFading());
}

static void test_very_long_fade_does_not_overflow() {
  const Scene scene = staticScene(65535);
  SceneMixer mixer;
  startWithFade(mixer, scene, std::numeric_limits<uint32_t>::max());
  mixer.advance(0x80000000U, 1.0F, kFlashHz);
  TEST_ASSERT_UINT16_WITHIN(1, 32768, value(mixer, Capability::Dimmer));
}

// Someone edits or deletes the scene while it is visible.
static void test_playing_scene_does_not_depend_on_the_original() {
  Scene scene = staticScene(60000);
  SceneMixer mixer;
  startWithFade(mixer, scene, 0);
  Scene original = movingScene(1.0F);
  original.fadeMs = 0;
  mixer.start(original);
  original = Scene();
  mixer.advance(500, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(mixer, Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(65535, value(mixer, Capability::Green));
}

// Scenes start and interrupt each other at any time. Nothing may jump.
static void test_scene_changes_never_jump() {
  Scene scenes[] = {movingScene(0.2F), staticScene(20000), movingScene(-0.4F)};
  scenes[2].movements[0].center = {50000, 10000};
  SceneMixer mixer;
  startWithFade(mixer, scenes[0], 0);
  FixtureState last = mixer.states()[0];
  constexpr Capability kContinuous[] = {Capability::Dimmer, Capability::Red, Capability::Green,
                                        Capability::Pan, Capability::Tilt};
  for (int frame = 1; frame < 2000; ++frame) {
    if (frame % 33 == 0) {
      // 33 frames are 825 ms: every fade is interrupted before it ends.
      startWithFade(mixer, scenes[(frame / 33) % 3], 1000);
      for (const Capability c : kContinuous) {
        TEST_ASSERT_UINT16_WITHIN(1, last.get(c), mixer.states()[0].get(c));
      }
    }
    mixer.advance(25, 1.0F, kFlashHz);
    for (const Capability c : kContinuous) {
      const int change = std::abs(int{mixer.states()[0].get(c)} - int{last.get(c)});
      TEST_ASSERT_LESS_THAN_INT(4000, change);  // fade 1639 plus fastest effect
    }
    last = mixer.states()[0];
  }
}

// With 3 points and 2 beats for each, a round takes 6 beats.
static void test_points_are_reached_on_beats() {
  Scene scene = movingScene(0.1F);
  Movement& movement = scene.movements[0];
  movement.shape = MovementShape::Points;
  movement.beatsPerCycle = 2;
  movement.hold = 32768;
  movement.pointCount = 3;
  movement.points = {PanTilt{1000, 0}, PanTilt{30000, 0}, PanTilt{60000, 0}};
  for (const float direction : {0.1F, -0.1F}) {
    movement.cyclesPerSecond = direction;
    const uint16_t second = direction > 0.0F ? 30000 : 60000;
    const uint16_t third = direction > 0.0F ? 60000 : 30000;
    const uint16_t expected[] = {1000, 1000, second, second, third, third, 1000, 1000};
    ScenePlayer player;
    FixtureStates states;
    BeatTime time;
    time.bpm = 120.0F;
    player.start(scene, time);
    for (const uint16_t pan : expected) {
      player.advance(0, 1.0F, kFlashHz, time);
      player.render(states);
      TEST_ASSERT_UINT16_WITHIN(2, pan, states[0].get(Capability::Pan));
      time.position += BeatTime::kBeat;
    }
  }
}

static Scene wavingScene(DimmerShape shape, float cyclesPerSecond) {
  Scene scene = staticScene(kFullValue);
  scene.dimmerCount = 1;
  scene.dimmers[0].shape = shape;
  scene.dimmers[0].cyclesPerSecond = cyclesPerSecond;
  scene.assignments[0].dimmer = 0;
  return scene;
}

static uint16_t dimmerOf(const ScenePlayer& player, size_t fixture = 0) {
  FixtureStates states;
  player.render(states);
  return states[fixture].get(Capability::Dimmer);
}

static void test_dimmer_validation() {
  Scene scene = wavingScene(DimmerShape::Sine, 1.0F);
  TEST_ASSERT_TRUE(scene.isValid(1));
  scene.assignments[0].dimmer = 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene.assignments[0].dimmer = -2;
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = wavingScene(DimmerShape::Sine, NAN);
  TEST_ASSERT_FALSE(scene.isValid(1));
  scene = wavingScene(DimmerShape::Sine, 1.0F);
  scene.dimmerCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid(1));
}

static void test_wave_scales_the_base_dimmer() {
  Scene scene = wavingScene(DimmerShape::RampDown, 1.0F);
  scene.assignmentCount = 2;
  scene.assignments[1] = scene.assignments[0];
  scene.assignments[1].fixture = 1;
  scene.assignments[1].dimmerOffset = 0x80000000U;
  scene.assignments[0].base.set(Capability::Dimmer, 30000);
  ScenePlayer player;
  player.start(scene);
  TEST_ASSERT_EQUAL_UINT16(30000, dimmerOf(player));
  TEST_ASSERT_UINT16_WITHIN(1, 32768, dimmerOf(player, 1));
  player.advance(250, 2.0F, kFlashHz);
  TEST_ASSERT_UINT16_WITHIN(1, 15000, dimmerOf(player));
  TEST_ASSERT_EQUAL_UINT16(kFullValue, dimmerOf(player, 1));
}

static void test_wave_follows_beats() {
  Scene scene = wavingScene(DimmerShape::RampDown, 0.1F);
  scene.dimmers[0].beatsPerCycle = 2;
  ScenePlayer player;
  BeatTime time;
  time.bpm = 120.0F;
  player.start(scene, time);
  for (const uint16_t expected : {65535, 32768, 65535, 32768}) {
    player.advance(0, 1.0F, kFlashHz, time);
    TEST_ASSERT_UINT16_WITHIN(1, expected, dimmerOf(player));
    time.position += BeatTime::kBeat;
  }
}

// Counts how often a value rises above the middle in 20 seconds.
static int flashesIn20Seconds(const Scene& scene, bool beats, float limit) {
  ScenePlayer player;
  FixtureStates states;
  BeatTime time;
  time.bpm = beats ? 240.0F : 0.0F;
  player.start(scene, time);
  int flashes = 0;
  bool wasBright = true;
  for (int ms = 0; ms < 20000; ms += 5) {
    time.position += static_cast<uint64_t>(static_cast<double>(time.bpm) / 60000.0 * 5.0 *
                                           static_cast<double>(BeatTime::kBeat));
    player.advance(5, 100.0F, limit, time);
    player.render(states);
    const float light = static_cast<float>(states[0].get(Capability::Dimmer)) / 65535.0F *
                        static_cast<float>(states[0].get(Capability::Red)) / 65535.0F;
    const bool bright = light > 0.5F;
    if (bright && !wasBright) ++flashes;
    wasBright = bright;
  }
  return flashes;
}

static void test_flash_limit_covers_color_and_brightness_together() {
  for (const bool beats : {false, true}) {
    for (const bool colors : {false, true}) {
      Scene scene = wavingScene(DimmerShape::Pulse, 5.0F);
      scene.assignments[0].base.set(Capability::Red, kFullValue);
      scene.dimmers[0].beatsPerCycle = beats ? 1 : 0;
      if (colors) {
        scene.gradientCount = 1;
        scene.gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 0, 0}};
        scene.gradients[0].colorCount = 2;
        scene.gradients[0].cyclesPerSecond = 4.0F;
        scene.gradients[0].beatsPerColor = beats ? 1 : 0;
        scene.assignments[0].gradient = 0;
      }
      const int flashes = flashesIn20Seconds(scene, beats, 2.0F);
      TEST_ASSERT_GREATER_THAN_INT(0, flashes);
      TEST_ASSERT_LESS_OR_EQUAL_INT(41, flashes);
    }
  }
}

// Two effects on the same fixture get half of the limit each.
static void test_color_and_brightness_share_the_flash_limit() {
  Scene scene = wavingScene(DimmerShape::RampDown, 5.0F);
  scene.gradientCount = 1;
  scene.gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 0, 0}};
  scene.gradients[0].colorCount = 2;
  scene.assignments[0].gradient = 0;
  ScenePlayer player;
  player.start(scene);
  player.advance(250, 1.0F, 2.0F);  // at 1 Hz
  TEST_ASSERT_UINT16_WITHIN(1, 49151, dimmerOf(player));
  scene.gradients[0].colorCount = 1;  // never changes
  player.start(scene);
  player.advance(250, 1.0F, 2.0F);  // at 2 Hz
  TEST_ASSERT_UINT16_WITHIN(1, 32768, dimmerOf(player));
}

// Which of the fixtures 0 to 3 are lit, for example "X--X".
static std::string litFixtures(const ScenePlayer& player) {
  std::string text;
  for (size_t i = 0; i < 4; ++i) text += dimmerOf(player, i) > 32768 ? 'X' : '-';
  return text;
}

static Scene chasingScene() {
  Scene scene = wavingScene(DimmerShape::Chase, 1.0F);
  scene.assignmentCount = 4;
  // The order of the assignments does not matter.
  for (uint8_t i = 0; i < 4; ++i) {
    scene.assignments[i] = scene.assignments[0];
    scene.assignments[i].fixture = static_cast<uint8_t>(3 - i);
    scene.assignments[i].dimmerOffset = i * 0x30000000U;  // has no effect
  }
  return scene;
}

static void test_chase_follows_the_patch() {
  Scene scene = chasingScene();
  ScenePlayer player;
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);  // the middle of the first step
  for (const char* expected : {"X---", "-X--", "--X-", "---X", "X---"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
  scene.assignments[1].dimmer = FixtureAssignment::kNone;  // fixture 2 is always on
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  for (const char* expected : {"X-X-", "-XX-", "--XX", "X-X-"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
}

static void test_chase_steps_on_beats() {
  Scene scene = chasingScene();
  scene.dimmers[0].beatsPerCycle = 2;
  for (const float direction : {1.0F, -1.0F}) {
    scene.dimmers[0].cyclesPerSecond = direction;
    ScenePlayer player;
    BeatTime time;
    time.bpm = 120.0F;
    player.start(scene, time);
    time.position += BeatTime::kBeat / 2;
    const bool forward = direction > 0.0F;
    for (const char* expected : {forward ? "X---" : "---X", forward ? "-X--" : "--X-",
                                 forward ? "--X-" : "-X--", forward ? "---X" : "X---"}) {
      for (int beat = 0; beat < 2; ++beat) {
        player.advance(0, 1.0F, kFlashHz, time);
        TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
        time.position += BeatTime::kBeat;
      }
    }
  }
}

static void test_flash_limit_covers_chases() {
  for (size_t pattern = 0; pattern < kChasePatternCount; ++pattern) {
    for (const uint8_t fixtures : {uint8_t{1}, uint8_t{2}, uint8_t{3}, uint8_t{4}}) {
      for (const bool beats : {false, true}) {
        Scene scene = chasingScene();
        scene.assignmentCount = fixtures;
        for (uint8_t i = 0; i < fixtures; ++i) scene.assignments[i].fixture = i;
        for (FixtureAssignment& assignment : scene.assignments) {
          assignment.base.set(Capability::Red, kFullValue);
        }
        scene.dimmers[0].pattern = static_cast<ChasePattern>(pattern);
        scene.dimmers[0].cyclesPerSecond = 5.0F;
        scene.dimmers[0].beatsPerCycle = beats ? 1 : 0;
        TEST_ASSERT_LESS_OR_EQUAL_INT(41, flashesIn20Seconds(scene, beats, 2.0F));
      }
    }
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_scene_validation);
  RUN_TEST(test_player_combines_base_values_and_effects);
  RUN_TEST(test_player_applies_speed_and_offsets);
  RUN_TEST(test_player_limits_flashes);
  RUN_TEST(test_first_scene_fades_in_from_dark);
  RUN_TEST(test_scene_without_fade_starts_at_once);
  RUN_TEST(test_discrete_values_switch_in_the_middle);
  RUN_TEST(test_fade_covers_the_full_16_bit_range);
  RUN_TEST(test_very_long_fade_does_not_overflow);
  RUN_TEST(test_playing_scene_does_not_depend_on_the_original);
  RUN_TEST(test_scene_changes_never_jump);
  RUN_TEST(test_points_are_reached_on_beats);
  RUN_TEST(test_dimmer_validation);
  RUN_TEST(test_wave_scales_the_base_dimmer);
  RUN_TEST(test_wave_follows_beats);
  RUN_TEST(test_flash_limit_covers_color_and_brightness_together);
  RUN_TEST(test_color_and_brightness_share_the_flash_limit);
  RUN_TEST(test_chase_follows_the_patch);
  RUN_TEST(test_chase_steps_on_beats);
  RUN_TEST(test_flash_limit_covers_chases);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <memory>
#include <string>

#include "uniglow/jockey.h"

using namespace uniglow;

constexpr uint32_t kFrameMs = 25;
constexpr uint32_t kSecond = 1000;

static std::unique_ptr<Show> show;
static LightJockey jockey;
static LayerTable layers;
static PartSet held;
static Tempo tempo;
static bool silence;
static float soundChange;
static float energy;
constexpr EnergySet kAll{true, true, true};
constexpr EnergySet kCalm{true, false, false};
constexpr EnergySet kNormal{false, true, false};
constexpr EnergySet kStrong{false, false, true};
static uint32_t now;

static uint32_t addScene(std::initializer_list<ScenePart> parts,
                         std::initializer_list<uint32_t> groups, const EnergySet& levels = kAll) {
  const size_t index = show->sceneCount++;
  const auto id = static_cast<uint32_t>(index + 1);
  show->sceneInfo[index] = {id, 1};
  Scene& scene = show->scenes[index];
  for (const ScenePart part : parts) scene.control(part);
  for (const uint32_t group : groups) {
    scene.targets[scene.targetCount].isGroup = true;
    scene.targets[scene.targetCount++].id = group;
  }
  scene.automation = {true, levels};
  return id;
}

static void start(uint32_t scene) { startScene(layers, *show, show->findScene(scene)); }

static uint32_t layer(size_t fixture, ScenePart part) { return layers.get(fixture, part); }
static uint32_t color(size_t fixture = 0) { return layer(fixture, ScenePart::Color); }

static bool step() {
  now += kFrameMs;
  AudioFeatures features;
  features.silence = silence;
  features.soundChange = soundChange;
  features.energy = energy;
  return jockey.update(now, features, tempo, *show, held, layers);
}

// Returns the time until the first change, or 0.
static uint32_t run(uint32_t durationMs) {
  uint32_t changedAt = 0;
  for (uint32_t time = kFrameMs; time <= durationMs; time += kFrameMs) {
    if (step() && changedAt == 0) changedAt = time;
  }
  return changedAt;
}

static void setTempo(float bpm, bool isCertain = true) {
  tempo.bpm = bpm;
  tempo.isCertain = isCertain;
}

static void nextLook() {
  jockey.requestNextLook();
  step();
}

// Fixture 0 is a spot in group 1, fixture 1 a head in group 2.
void setUp() {
  show = std::make_unique<Show>();
  FixtureProfile spot;
  spot.footprint = 1;
  spot.mappingCount = 1;
  spot.mappings[0] = {Capability::Red, 0};
  FixtureProfile head;
  head.footprint = 2;
  head.mappingCount = 2;
  head.mappings[0] = {Capability::Red, 0};
  head.mappings[1] = {Capability::Pan, 1};
  show->patch.add(spot, *DmxAddress::fromNumber(1));
  show->patch.add(head, *DmxAddress::fromNumber(2));
  for (size_t i = 0; i < 2; ++i) {
    show->fixtures[i].id = static_cast<uint32_t>(i + 11);
    show->groups[i].add(i);
    show->groupInfo[i].id = static_cast<uint32_t>(i + 1);
  }
  show->groupCount = 2;
  show->config.automation.variationMs = 0;
  layers = LayerTable();
  jockey = LightJockey();
  held = {};
  silence = false;
  soundChange = 0.0F;
  energy = 0.5F;
  setTempo(120.0F);
  now = 0xFFFFFFFFU - 60 * kSecond;  // the clock overflows in most tests
  jockey.setAutomatic(true);
  step();
}
void tearDown() {}

// --- Timing ---

static void test_manual_mode_changes_nothing() {
  jockey.setAutomatic(false);
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  TEST_ASSERT_EQUAL_UINT32(0, run(400 * kSecond));
  silence = true;
  run(5 * kSecond);
  silence = false;
  setTempo(90.0F);
  TEST_ASSERT_EQUAL_UINT32(0, run(700 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(1, color());
  // The user can still ask for another look.
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(2, color());
  // Turned on, the current look counts as new.
  jockey.setAutomatic(true);
  TEST_ASSERT_EQUAL_UINT32(0, run(89 * kSecond));
}

static void test_look_changes_after_the_maximum_time() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  // Without a turn of the music, it waits a little longer.
  TEST_ASSERT_EQUAL_UINT32(330 * kSecond, run(331 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(2, color());
  // The beat returns after a break.
  run(290 * kSecond);
  TEST_ASSERT_EQUAL_UINT32(2, color());
  tempo.isCertain = false;
  TEST_ASSERT_EQUAL_UINT32(0, run(15 * kSecond));
  tempo.isCertain = true;
  TEST_ASSERT_TRUE(step());
  TEST_ASSERT_EQUAL_UINT32(1, color());
}

static void test_short_doubts_about_the_beat_are_no_turn() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(290 * kSecond);
  for (int i = 0; i < 20; ++i) {
    tempo.isCertain = i % 2 != 0;
    if (i == 0) step();  // losing the beat is a turn, but too early for a change
    TEST_ASSERT_EQUAL_UINT32(0, run(kSecond));
  }
}

static void test_look_changes_with_music_after_silence() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2}, kCalm);
  addScene({ScenePart::Color}, {1, 2}, kStrong);
  run(100 * kSecond);
  silence = true;
  setTempo(0.0F, false);
  energy = 0.0F;
  TEST_ASSERT_EQUAL_UINT32(0, run(600 * kSecond));  // never in silence
  silence = false;
  // Waits for the energy, so that the scene fits.
  TEST_ASSERT_EQUAL_UINT32(0, run(5 * kSecond));
  energy = 0.9F;
  setTempo(140.0F);
  TEST_ASSERT_EQUAL_UINT32(kSecond, run(kSecond));
  TEST_ASSERT_EQUAL_UINT32(3, color());
  // The new tempo is not reported as another song.
  TEST_ASSERT_EQUAL_UINT32(0, run(200 * kSecond));
}

static void test_music_without_a_tempo_also_changes_the_look() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(100 * kSecond);
  silence = true;
  setTempo(0.0F, false);
  run(3 * kSecond);
  silence = false;
  TEST_ASSERT_EQUAL_UINT32(6 * kSecond, run(20 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(2, color());
}

static void test_look_changes_with_a_new_tempo() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(100 * kSecond);
  setTempo(100.0F);  // too short
  run(5 * kSecond);
  setTempo(120.0F);
  TEST_ASSERT_EQUAL_UINT32(0, run(20 * kSecond));
  setTempo(60.0F);  // the same music, counted differently
  TEST_ASSERT_EQUAL_UINT32(0, run(20 * kSecond));
  setTempo(100.0F);
  const uint32_t changedAt = run(20 * kSecond);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(8 * kSecond, changedAt);
  TEST_ASSERT_LESS_THAN_UINT32(9 * kSecond, changedAt);
  TEST_ASSERT_EQUAL_UINT32(2, color());
}

static void test_slow_tempo_changes_belong_to_the_song() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(20 * kSecond);
  for (int i = 0; i < 270; ++i) {
    setTempo(tempo.bpm + 0.1F);
    TEST_ASSERT_EQUAL_UINT32(0, run(kSecond));
  }
}

static void test_look_changes_with_a_new_sound() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(100 * kSecond);
  soundChange = 0.49F;
  TEST_ASSERT_EQUAL_UINT32(0, run(20 * kSecond));
  soundChange = 0.5F;
  TEST_ASSERT_TRUE(step());
  TEST_ASSERT_EQUAL_UINT32(2, color());
  // The same song is not reported again, even if the value moves a little.
  for (int i = 0; i < 20; ++i) {
    soundChange = i % 2 == 0 ? 0.36F : 1.0F;
    TEST_ASSERT_EQUAL_UINT32(0, run(5 * kSecond));
  }
  soundChange = 0.3F;  // familiar by now
  TEST_ASSERT_EQUAL_UINT32(0, run(20 * kSecond));
  soundChange = 0.6F;
  TEST_ASSERT_TRUE(step());
  TEST_ASSERT_EQUAL_UINT32(1, color());
}

static void test_sound_can_be_ignored() {
  show->config.automation.minSoundChange = 0.0F;
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  soundChange = 1.0F;
  TEST_ASSERT_EQUAL_UINT32(0, run(200 * kSecond));
  show->config.automation.minSoundChange = 0.5F;
  soundChange = NAN;
  TEST_ASSERT_EQUAL_UINT32(0, run(100 * kSecond));
}

// Otherwise the look would change again as soon as the minimum time is over.
static void test_signs_shortly_after_each_other_are_one_song() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(100 * kSecond);
  setTempo(100.0F);
  TEST_ASSERT_GREATER_THAN_UINT32(0, run(20 * kSecond));
  soundChange = 1.0F;
  TEST_ASSERT_EQUAL_UINT32(0, run(200 * kSecond));
}

static void test_early_new_song_waits_for_the_minimum_time() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  run(30 * kSecond);
  setTempo(90.0F);
  TEST_ASSERT_EQUAL_UINT32(60 * kSecond, run(100 * kSecond));
}

static void test_scenes_of_the_user_stay_for_a_while() {
  show->config.automation.variationMs = 20000;
  const uint32_t blue = addScene({ScenePart::Color}, {1, 2});
  addScene({ScenePart::Color}, {1, 2});
  addScene({ScenePart::Movement}, {2});
  addScene({ScenePart::Movement}, {2});
  run(85 * kSecond);
  setTempo(90.0F);  // a new song that is still waiting
  start(blue);
  jockey.keepLook();
  TEST_ASSERT_EQUAL_UINT32(0, run(89 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(blue, color());
}

static void test_times_can_be_changed() {
  show->config.automation = {10000, 20000, 0, 0.5F, true};
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  TEST_ASSERT_EQUAL_UINT32(50 * kSecond, run(51 * kSecond));
}

// --- Variations ---

static void test_movement_and_brightness_vary_in_turn() {
  show->config.automation.variationMs = 60000;
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  for (int i = 0; i < 2; ++i) addScene({ScenePart::Brightness}, {1, 2});  // 3 and 4
  for (int i = 0; i < 2; ++i) addScene({ScenePart::Movement}, {2});       // 5 and 6
  // Scenes for several parts would change the color.
  addScene({ScenePart::Color, ScenePart::Movement}, {2});
  start(3);
  start(5);
  TEST_ASSERT_EQUAL_UINT32(60 * kSecond, run(61 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(6, layer(1, ScenePart::Movement));
  TEST_ASSERT_EQUAL_UINT32(3, layer(1, ScenePart::Brightness));
  TEST_ASSERT_EQUAL_UINT32(59 * kSecond, run(60 * kSecond));
  TEST_ASSERT_EQUAL_UINT32(6, layer(1, ScenePart::Movement));
  TEST_ASSERT_EQUAL_UINT32(4, layer(1, ScenePart::Brightness));
  // Without the movement, the brightness is always next.
  held[static_cast<size_t>(ScenePart::Movement)] = true;
  run(60 * kSecond);
  TEST_ASSERT_EQUAL_UINT32(3, layer(1, ScenePart::Brightness));
  TEST_ASSERT_EQUAL_UINT32(6, layer(1, ScenePart::Movement));
  TEST_ASSERT_EQUAL_UINT32(1, color());
  silence = true;
  TEST_ASSERT_EQUAL_UINT32(0, run(100 * kSecond));
}

static void addGoboToTheHead() {
  FixtureProfile head = show->patch.profile(1);
  head.footprint = 3;
  head.mappings[head.mappingCount++] = {Capability::Gobo, 2};
  TEST_ASSERT_TRUE(show->patch.set(1, head, show->patch.address(1)) == PatchResult::Ok);
}

static void test_beam_varies_in_turn() {
  addGoboToTheHead();
  show->config.automation.variationMs = 60000;
  for (const ScenePart part : {ScenePart::Brightness, ScenePart::Movement, ScenePart::Beam}) {
    start(addScene({part}, {2}));  // 1, 3 and 5
    addScene({part}, {2});         // 2, 4 and 6
  }
  const auto next = [] {
    run(60 * kSecond);
    return std::to_string(layer(1, ScenePart::Brightness)) +
           std::to_string(layer(1, ScenePart::Movement)) +
           std::to_string(layer(1, ScenePart::Beam));
  };
  TEST_ASSERT_EQUAL_STRING("145", next().c_str());
  TEST_ASSERT_EQUAL_STRING("245", next().c_str());
  TEST_ASSERT_EQUAL_STRING("246", next().c_str());
  TEST_ASSERT_EQUAL_STRING("236", next().c_str());
  // Without a change to the beam, the movement is next.
  held[static_cast<size_t>(ScenePart::Beam)] = true;
  nextLook();
  const std::string look = next();
  TEST_ASSERT_EQUAL_UINT32(6, layer(1, ScenePart::Beam));
  TEST_ASSERT_TRUE(look != next());
  TEST_ASSERT_EQUAL_UINT32(6, layer(1, ScenePart::Beam));
}

static void test_beam_follows_the_energy() {
  addGoboToTheHead();
  const uint32_t normal = addScene({ScenePart::Beam}, {2}, kNormal);
  const uint32_t other = addScene({ScenePart::Beam}, {2}, kNormal);
  const uint32_t strong = addScene({ScenePart::Beam}, {2}, kStrong);
  start(normal);
  run(70 * kSecond);
  TEST_ASSERT_EQUAL_UINT32(normal, layer(1, ScenePart::Beam));  // still fits
  energy = 0.9F;
  run(20 * kSecond);
  TEST_ASSERT_EQUAL_UINT32(strong, layer(1, ScenePart::Beam));
  energy = 0.5F;
  run(40 * kSecond);
  TEST_ASSERT_EQUAL_UINT32(other, layer(1, ScenePart::Beam));
  held[static_cast<size_t>(ScenePart::Beam)] = true;
  energy = 0.9F;
  run(40 * kSecond);
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(other, layer(1, ScenePart::Beam));
}

// --- Choice ---

static void test_every_scene_gets_its_turn() {
  for (int i = 0; i < 4; ++i) addScene({ScenePart::Color}, {1, 2});
  show->scenes[2].automation.enabled = false;
  start(2);
  std::string order;
  for (int i = 0; i < 6; ++i) {
    nextLook();
    order += std::to_string(color());
  }
  TEST_ASSERT_EQUAL_STRING("142142", order.c_str());
}

static void test_energy_decides_which_scenes_fit() {
  addScene({ScenePart::Color}, {1, 2}, kCalm);
  addScene({ScenePart::Color}, {1, 2}, {true, true, false});
  addScene({ScenePart::Color}, {1, 2}, kStrong);
  const auto next = [](float value) {
    energy = value;
    run(10 * kSecond);
    nextLook();
    return color();
  };
  TEST_ASSERT_EQUAL_UINT32(1, next(0.0F));
  TEST_ASSERT_EQUAL_UINT32(2, next(0.2F));
  TEST_ASSERT_EQUAL_UINT32(1, next(0.2F));
  TEST_ASSERT_EQUAL_UINT32(2, next(0.5F));
  TEST_ASSERT_EQUAL_UINT32(2, next(0.5F));  // nothing else fits
  TEST_ASSERT_EQUAL_UINT32(3, next(1.0F));
  TEST_ASSERT_EQUAL_UINT32(3, next(1.0F));
  show->scenes[2].automation.enabled = false;
  TEST_ASSERT_EQUAL_UINT32(2, next(1.0F));  // the closest one
  TEST_ASSERT_EQUAL_UINT32(2, next(1.0F));
  show->scenes[2].automation.enabled = true;
  // Right after a change, a new look already fits the new energy.
  TEST_ASSERT_EQUAL_UINT32(3, next(1.0F));
  energy = 0.1F;
  step();
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(1, color());
  TEST_ASSERT_EQUAL_UINT32(2, next(NAN));  // counts as calm
  // In silence, all fit.
  silence = true;
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(3, color());
}

// Scenes 1 and 2 are for the color, 3 and 4 for the brightness, 5 and 6 for the
// movement. The first one of each pair is for calm music, the other one for strong
// music. The calm ones are visible.
static void addPairs() {
  for (const ScenePart part : {ScenePart::Color, ScenePart::Brightness, ScenePart::Movement}) {
    start(addScene({part}, {1, 2}, kCalm));
    addScene({part}, {1, 2}, kStrong);
  }
  energy = 0.1F;
  run(40 * kSecond);
}

static void test_movement_and_brightness_follow_the_energy() {
  addPairs();
  TEST_ASSERT_TRUE((LayerTable::Row{1, 3, 5}) == layers.fixtures[1]);
  energy = 0.9F;
  const uint32_t changedAt = run(20 * kSecond);
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(8 * kSecond, changedAt);
  TEST_ASSERT_LESS_THAN_UINT32(9 * kSecond, changedAt);
  TEST_ASSERT_TRUE((LayerTable::Row{1, 4, 6}) == layers.fixtures[1]);
  // The next change needs a pause.
  energy = 0.1F;
  TEST_ASSERT_EQUAL_UINT32(30 * kSecond - (20 * kSecond - changedAt), run(20 * kSecond));
  TEST_ASSERT_TRUE((LayerTable::Row{1, 3, 5}) == layers.fixtures[1]);
  // The color follows with the next look.
  energy = 0.9F;
  run(270 * kSecond);
  TEST_ASSERT_TRUE((LayerTable::Row{2, 4, 6}) == layers.fixtures[1]);
}

static void test_short_and_small_changes_of_the_energy_do_not_count() {
  addPairs();
  for (int i = 0; i < 10; ++i) {
    energy = i % 2 == 0 ? 0.9F : 0.1F;
    TEST_ASSERT_EQUAL_UINT32(0, run(7 * kSecond));
  }
  show->scenes[3].automation.energy = kNormal;
  energy = 0.1F;
  run(10 * kSecond);
  energy = 0.36F;  // just above the limit
  TEST_ASSERT_EQUAL_UINT32(0, run(30 * kSecond));
  energy = 0.39F;
  TEST_ASSERT_GREATER_THAN_UINT32(0, run(10 * kSecond));
  energy = 0.31F;
  TEST_ASSERT_EQUAL_UINT32(0, run(60 * kSecond));
}

static void test_energy_changes_only_what_does_not_fit() {
  addPairs();
  show->scenes[2].automation.energy = kAll;   // the brightness fits already
  show->scenes[5].automation.energy = kCalm;  // no better movement
  energy = 0.9F;
  TEST_ASSERT_EQUAL_UINT32(0, run(60 * kSecond));
  TEST_ASSERT_TRUE((LayerTable::Row{1, 3, 5}) == layers.fixtures[1]);
}

static void test_energy_respects_the_user() {
  addPairs();
  const LayerTable calm = layers;
  const auto change = [&](float value) {
    energy = value;
    return run(50 * kSecond);
  };
  jockey.setAutomatic(false);
  TEST_ASSERT_EQUAL_UINT32(0, change(0.9F));
  change(0.1F);
  jockey.setAutomatic(true);
  show->config.automation.followEnergy = false;
  TEST_ASSERT_EQUAL_UINT32(0, change(0.9F));
  change(0.1F);
  show->config.automation.followEnergy = true;
  jockey.keepLook();
  TEST_ASSERT_EQUAL_UINT32(0, change(0.9F));
  change(0.1F);
  jockey.setAutomatic(false);
  jockey.setAutomatic(true);
  held[static_cast<size_t>(ScenePart::Movement)] = true;
  clearPart(layers, *show, ScenePart::Brightness, 0);
  TEST_ASSERT_GREATER_THAN_UINT32(0, change(0.9F));
  TEST_ASSERT_TRUE((LayerTable::Row{1, LayerTable::kOff, 0}) == layers.fixtures[0]);
  TEST_ASSERT_TRUE((LayerTable::Row{1, 4, 5}) == layers.fixtures[1]);
  layers = calm;
  silence = true;
  TEST_ASSERT_EQUAL_UINT32(0, change(0.1F));
}

static void test_a_look_covers_all_fixtures_and_parts() {
  addScene({ScenePart::Color}, {1});
  addScene({ScenePart::Color}, {2});
  addScene({ScenePart::Brightness}, {1, 2});
  addScene({ScenePart::Movement}, {2});
  addScene({ScenePart::Color, ScenePart::Movement}, {2});
  nextLook();
  TEST_ASSERT_TRUE((LayerTable::Row{1, 3, 0}) == layers.fixtures[0]);
  TEST_ASSERT_TRUE((LayerTable::Row{2, 3, 4}) == layers.fixtures[1]);
  nextLook();
  TEST_ASSERT_TRUE((LayerTable::Row{1, 3, 0}) == layers.fixtures[0]);
  TEST_ASSERT_TRUE((LayerTable::Row{5, 3, 5}) == layers.fixtures[1]);
}

static void test_held_parts_and_dark_fixtures_stay() {
  start(addScene({ScenePart::Color}, {1, 2}));
  addScene({ScenePart::Color}, {1, 2});
  addScene({ScenePart::Color, ScenePart::Movement}, {2});
  addScene({ScenePart::Movement}, {2});
  addScene({ScenePart::Brightness}, {1, 2});
  held[static_cast<size_t>(ScenePart::Color)] = true;
  clearPart(layers, *show, ScenePart::Brightness, 0);
  for (int i = 0; i < 3; ++i) {
    nextLook();
    TEST_ASSERT_TRUE((LayerTable::Row{1, LayerTable::kOff, 0}) == layers.fixtures[0]);
    TEST_ASSERT_TRUE((LayerTable::Row{1, 5, 4}) == layers.fixtures[1]);
  }
  held.fill(true);
  layers = LayerTable();
  nextLook();
  TEST_ASSERT_TRUE(layers.fixtures == LayerTable().fixtures);
}

static void test_nothing_to_choose_from() {
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(0, run(700 * kSecond));
  const uint32_t only = addScene({ScenePart::Color}, {1, 2});
  start(only);
  TEST_ASSERT_EQUAL_UINT32(0, run(700 * kSecond));
  show->sceneCount = 0;
  cleanLayers(layers, *show);
  nextLook();
  TEST_ASSERT_EQUAL_UINT32(0, color());
}

static void test_largest_show_and_reused_places() {
  while (show->sceneCount < kMaxScenes) addScene({ScenePart::Color}, {1, 2});
  // All scenes are replaced by new ones, more than can be remembered.
  for (int round = 0; round < 3; ++round) {
    for (size_t i = 0; i < kMaxScenes; ++i) {
      nextLook();
      TEST_ASSERT_EQUAL_UINT32(show->sceneInfo[i].id, color());
    }
    for (SceneInfo& info : show->sceneInfo) info.id += 1000;
    cleanLayers(layers, *show);
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_manual_mode_changes_nothing);
  RUN_TEST(test_look_changes_after_the_maximum_time);
  RUN_TEST(test_short_doubts_about_the_beat_are_no_turn);
  RUN_TEST(test_look_changes_with_music_after_silence);
  RUN_TEST(test_music_without_a_tempo_also_changes_the_look);
  RUN_TEST(test_look_changes_with_a_new_tempo);
  RUN_TEST(test_slow_tempo_changes_belong_to_the_song);
  RUN_TEST(test_look_changes_with_a_new_sound);
  RUN_TEST(test_sound_can_be_ignored);
  RUN_TEST(test_signs_shortly_after_each_other_are_one_song);
  RUN_TEST(test_early_new_song_waits_for_the_minimum_time);
  RUN_TEST(test_scenes_of_the_user_stay_for_a_while);
  RUN_TEST(test_times_can_be_changed);
  RUN_TEST(test_movement_and_brightness_vary_in_turn);
  RUN_TEST(test_beam_varies_in_turn);
  RUN_TEST(test_beam_follows_the_energy);
  RUN_TEST(test_every_scene_gets_its_turn);
  RUN_TEST(test_energy_decides_which_scenes_fit);
  RUN_TEST(test_movement_and_brightness_follow_the_energy);
  RUN_TEST(test_short_and_small_changes_of_the_energy_do_not_count);
  RUN_TEST(test_energy_changes_only_what_does_not_fit);
  RUN_TEST(test_energy_respects_the_user);
  RUN_TEST(test_a_look_covers_all_fixtures_and_parts);
  RUN_TEST(test_held_parts_and_dark_fixtures_stay);
  RUN_TEST(test_nothing_to_choose_from);
  RUN_TEST(test_largest_show_and_reused_places);
  return UNITY_END();
}

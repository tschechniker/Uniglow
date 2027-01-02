// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <cstdlib>
#include <memory>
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
  profile.footprint = 7;
  profile.mappingCount = 5;
  profile.mappings[0] = {Capability::Red, 0};
  profile.mappings[1] = {Capability::Gobo, 1};
  profile.mappings[2] = {Capability::Dimmer, 2};
  profile.mappings[3] = {Capability::Pan, 3, 4};
  profile.mappings[4] = {Capability::Tilt, 5, 6};
  return profile;
}();

// A show with one moving head at the end of the universe and three scenes that
// control everything. The scenes have the ids 1 to 3.
struct Fixture {
  std::unique_ptr<Show> show = std::make_unique<Show>();
  std::array<Scene, kMaxScenes>& scenes = show->scenes;
  EngineConfig config;

  Fixture() {
    addFixture(kMovingHead, 506);  // 506..512
    for (size_t i = 0; i < 3; ++i) {
      Scene& scene = scenes[i];
      show->sceneInfo[i] = {static_cast<uint32_t>(i + 1), 1};
      scene.parts.fill(true);
      scene.targetCount = 1;
      scene.targets[0].id = 1;
      scene.targets[0].base.set(Capability::Dimmer, static_cast<uint16_t>((i + 1) * 0x4000));
      scene.targets[0].movement = 0;
      scene.movementCount = 1;
      scene.movements[0].center.tilt = 45.0F;  // one round per cycle
      scene.fadeMs = 1000;
    }
    show->sceneCount = 3;
  }

  size_t addFixture(const FixtureProfile& profile, uint32_t address) {
    const size_t index = show->patch.freeIndex();
    TEST_ASSERT_TRUE(show->patch.set(index, profile, *DmxAddress::fromNumber(address)) ==
                     PatchResult::Ok);
    show->fixtures[index].id = ++lastFixtureId;
    return index;
  }

  uint32_t lastFixtureId = 0;
};

// Tells the engine about changes like the controller does.
struct TestEngine {
  explicit TestEngine(Fixture& fixture)
      : f(fixture), engine(std::make_unique<Engine>(fixture.config)) {
    showChanged();
  }

  void selectScene(size_t index) {
    startScene(layers, *f.show, index);
    engine->sync(*f.show, layers, false);
  }
  void clear(ScenePart part) {
    clearPart(layers, *f.show, part);
    engine->sync(*f.show, layers, false);
  }
  void showChanged() {
    cleanLayers(layers, *f.show);
    engine->sync(*f.show, layers, true);
  }
  void edited(size_t scene) {
    ++f.show->sceneInfo[scene].revision;
    showChanged();
  }
  void update(uint32_t nowMs, const AudioFeatures& features = {}) {
    engine->update(nowMs, features);
  }

  void setBaseSpeed(float speed) { engine->setBaseSpeed(speed); }
  void setMaster(float master) { engine->setMaster(master); }
  void setBlackout(bool blackout) { engine->setBlackout(blackout); }
  const Tempo& tempo() const { return engine->tempo(); }
  const Universe& universe() const { return engine->universe(); }
  const FixtureStates& states() const { return engine->states(); }
  bool isFading() const { return engine->isFading(); }
  float speed() const { return engine->speed(); }

  Fixture& f;
  LayerTable layers;
  std::unique_ptr<Engine> engine;
};

static uint8_t dimmer(const TestEngine& engine) { return engine.universe().get(507); }
static int pan(const TestEngine& engine) {
  return engine.universe().get(508) << 8 | engine.universe().get(509);
}

// Outputs that only send the used channels rely on it.
static void test_used_channels_only_depend_on_the_patch() {
  Fixture f;
  f.show->patch.remove(0);
  f.show->fixtures[0].id = 0;
  f.addFixture(kMovingHead, 21);  // 21..27
  TestEngine engine(f);
  engine.update(0);
  TEST_ASSERT_EQUAL(27, engine.universe().usedSize());
  engine.setBlackout(true);
  engine.update(25);
  TEST_ASSERT_EQUAL(27, engine.universe().usedSize());
  f.show->patch.remove(0);
  f.show->fixtures[0].id = 0;
  engine.showChanged();
  engine.update(50);
  TEST_ASSERT_EQUAL(0, engine.universe().usedSize());
}

static void test_engine_is_dark_without_a_scene() {
  Fixture f;
  TestEngine engine(f);
  engine.update(0);
  engine.update(1000);
  TEST_ASSERT_FALSE(engine.isFading());
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  Engine unused;  // knows no show at all
  unused.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(0, unused.universe().get(0));
}

static void test_engine_ignores_unknown_scenes() {
  Fixture f;
  TestEngine engine(f);
  engine.selectScene(2);
  engine.update(0);
  engine.update(1000);
  engine.layers.set(0, ScenePart::Brightness, 77);
  engine.engine->sync(*f.show, engine.layers, false);
  engine.update(1025);
  engine.update(3000);
  TEST_ASSERT_EQUAL_HEX8(0xFF, dimmer(engine));  // still has a color, but no brightness
}

static void test_engine_fades_to_the_selected_scene() {
  Fixture f;
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(5000, AudioFeatures());  // the first update sets the start time
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  engine.update(5500, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x20, dimmer(engine));
  TEST_ASSERT_TRUE(engine.isFading());
  engine.selectScene(0);  // must not restart the fade
  engine.update(6000, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  TEST_ASSERT_FALSE(engine.isFading());
}

static void test_effects_can_ignore_the_tempo() {
  Fixture f;
  f.scenes[0].fadeMs = 0;
  f.scenes[0].movements[0].followsTempo = false;
  TestEngine engine(f);
  TestEngine reference(f);
  SimulatedFeatures source;
  source.setBpm(200.0F);
  engine.selectScene(0);
  reference.selectScene(0);
  for (uint32_t now = 0; now < 10000; now += 25) {
    engine.update(now, source.update(now));
    reference.update(now);  // without music
    TEST_ASSERT_EQUAL_INT(pan(reference), pan(engine));
  }
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.667F, engine.speed());
}

static void test_base_speed_and_tempo_are_combined() {
  Fixture f;
  TestEngine engine(f);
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
  TestEngine wrapping(f);
  TestEngine reference(f);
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
  TestEngine engine(f);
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
  TestEngine engine(f);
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

static void test_fixed_channels_never_change() {
  Fixture f;
  FixtureProfile profile;
  profile.footprint = 3;
  profile.mappingCount = 1;
  profile.mappings[0] = {Capability::Red, 1};
  profile.fixedCount = 2;
  profile.fixedChannels[0] = {0, 42};
  profile.fixedChannels[1] = {2, 255};  // for example a dimmer that is always open
  f.addFixture(profile, 1);
  TestEngine engine(f);
  uint32_t now = 0;
  const auto check = [&](uint8_t red) {
    engine.update(now += 5000);
    TEST_ASSERT_EQUAL_UINT8(42, engine.universe().get(0));
    TEST_ASSERT_EQUAL_UINT8(red, engine.universe().get(1));
    TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(2));
  };
  check(0);  // without a scene
  f.scenes[0].targets[1].id = 2;
  f.scenes[0].targets[1].base.set(Capability::Dimmer, 65535).set(Capability::Red, 65535);
  f.scenes[0].targetCount = 2;
  engine.edited(0);
  engine.selectScene(0);
  check(255);
  engine.setMaster(0.0F);
  check(0);
  engine.setMaster(1.0F);
  engine.setBlackout(true);
  check(0);
}

// Other values could start a strobe program in the light.
static void test_dimmer_never_leaves_its_range() {
  Fixture f;
  FixtureProfile profile = kMovingHead;
  profile.dimmer = {2, 8, 134};
  TEST_ASSERT_TRUE(f.show->patch.set(0, profile, f.show->patch.address(0)) == PatchResult::Ok);
  for (const size_t bright : {0, 2}) {
    f.scenes[bright].targets[0].base.set(Capability::Dimmer, 65535);
  }
  f.scenes[1].targets[0].base.set(Capability::Dimmer, 0);
  TestEngine engine(f);
  uint32_t now = 0;
  const auto run = [&](uint8_t last) {
    for (int i = 0; i < 200; ++i) {
      engine.update(now += 10);
      const uint8_t value = dimmer(engine);
      TEST_ASSERT_TRUE(value == 2 || (value >= 8 && value <= 134));
    }
    TEST_ASSERT_EQUAL_UINT8(last, dimmer(engine));
  };
  run(2);  // without a scene
  engine.selectScene(0);
  run(134);
  engine.selectScene(1);
  run(2);
  engine.selectScene(2);
  run(134);
  for (int i = 100; i >= 0; --i) {
    engine.setMaster(static_cast<float>(i) / 100.0F);
    engine.update(now += 10);
    const uint8_t value = dimmer(engine);
    TEST_ASSERT_TRUE(value == 2 || (value >= 8 && value <= 134));
  }
  run(2);
  engine.setMaster(1.0F);
  run(134);
  engine.setBlackout(true);
  run(2);
}

// Three red sections with a shared dimmer.
static FixtureProfile makeBar() {
  FixtureProfile bar;
  bar.footprint = 4;
  bar.sectionCount = 3;
  bar.mappingCount = 4;
  bar.mappings[0] = {Capability::Dimmer, 0, ChannelMapping::kNoFine, ChannelMapping::kShared};
  for (uint8_t i = 0; i < 3; ++i) {
    bar.mappings[1U + i] = {Capability::Red, static_cast<uint16_t>(1 + i), ChannelMapping::kNoFine,
                            i};
  }
  return bar;
}

static void test_sections_are_controlled_separately() {
  Fixture f;
  const size_t bar = f.addFixture(makeBar(), 1);
  for (size_t i = 1; i < 3; ++i) {
    f.show->fixtures[f.show->patch.section(bar, i)].id = ++f.lastFixtureId;
  }
  TestEngine engine(f);
  uint32_t now = 0;
  const auto check = [&](uint8_t dimmer, uint8_t a, uint8_t b, uint8_t c) {
    engine.update(now += 25);
    engine.update(now += 5000);
    const std::array<uint8_t, 4> expected = {dimmer, a, b, c};
    for (size_t i = 0; i < 4; ++i) {
      TEST_ASSERT_UINT8_WITHIN(1, expected[i], engine.universe().get(i));
    }
  };
  check(0, 0, 0, 0);
  // A scene for the first and one for the last section.
  for (size_t i = 0; i < 2; ++i) {
    f.scenes[i].targets[0].id = i == 0 ? 2 : 4;
    f.scenes[i].targets[0].base.set(Capability::Red, 65535);
    f.scenes[i].targets[0].base.set(Capability::Dimmer, i == 0 ? 65535 : 32768);
    engine.edited(i);
  }
  engine.selectScene(1);
  check(128, 0, 0, 255);
  engine.selectScene(0);
  check(255, 255, 0, 128);
  engine.setMaster(0.5F);
  check(128, 255, 0, 128);
  engine.setBlackout(true);
  check(0, 0, 0, 0);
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
  f.addFixture(wheel, 1);
  f.addFixture(rgb, 3);
  Scene& scene = f.scenes[0];
  scene.fadeMs = 0;
  scene.targetCount = 3;
  scene.targets[1].id = 2;
  scene.targets[1].base.set(Capability::Gobo, 40);
  scene.targets[2].id = 3;
  scene.targets[2].base.set(Capability::Dimmer, kFullValue).set(Capability::Red, kFullValue);
  TestEngine engine(f);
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

static void removeScene(Show& show, size_t index) {
  for (size_t i = index; i + 1 < show.sceneCount; ++i) {
    show.scenes[i] = show.scenes[i + 1];
    show.sceneInfo[i] = show.sceneInfo[i + 1];
  }
  --show.sceneCount;
}

static void test_removed_scenes() {
  Fixture f;
  TestEngine engine(f);
  engine.selectScene(2);
  engine.update(0);
  engine.update(1000);
  TEST_ASSERT_EQUAL_HEX8(0xC0, dimmer(engine));

  // Another scene was removed: the active one continues with a new index.
  removeScene(*f.show, 0);
  engine.showChanged();
  engine.update(1025);
  TEST_ASSERT_EQUAL_HEX8(0xC0, dimmer(engine));
  TEST_ASSERT_FALSE(engine.isFading());

  // The active scene was removed: fade out without a jump.
  removeScene(*f.show, 1);
  const int position = pan(engine);
  engine.showChanged();
  engine.update(1050);
  TEST_ASSERT_UINT8_WITHIN(5, 0xC0, dimmer(engine));
  TEST_ASSERT_INT_WITHIN(500, position, pan(engine));
  engine.update(5000);
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  TEST_ASSERT_EQUAL_HEX16(kCenterValue, pan(engine));
}

static void test_edited_scene_does_not_jump() {
  Fixture f;
  TestEngine engine(f);
  engine.selectScene(0);
  uint32_t now = 0;
  for (; now <= 3000; now += 25) engine.update(now, AudioFeatures());
  const int before = pan(engine);
  f.scenes[0].targets[0].base.set(Capability::Dimmer, 0xF000);
  engine.edited(0);
  engine.update(now, AudioFeatures());
  TEST_ASSERT_INT_WITHIN(300, before, pan(engine));
  TEST_ASSERT_UINT8_WITHIN(16, 0x40, dimmer(engine));
  TestEngine reference(f);
  reference.selectScene(0);
  for (uint32_t t = 0; t <= 4000; t += 25) reference.update(t, AudioFeatures());
  for (now += 25; now <= 4000; now += 25) engine.update(now, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0xF0, dimmer(engine));
  TEST_ASSERT_INT_WITHIN(2, pan(reference), pan(engine));  // the effect was not restarted
}

static void test_moved_fixture_leaves_no_values_behind() {
  Fixture f;
  f.scenes[0].fadeMs = 0;
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0, AudioFeatures());
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  f.show->patch.set(0, kMovingHead, *DmxAddress::fromNumber(1));
  engine.showChanged();
  engine.update(25, AudioFeatures());
  TEST_ASSERT_EQUAL_UINT8(0, dimmer(engine));
  TEST_ASSERT_EQUAL_HEX8(0x40, engine.universe().get(2));
}

static void test_config_can_change() {
  Fixture f;
  TestEngine engine(f);
  SimulatedFeatures source;
  source.setBpm(180.0F);
  uint32_t now = 0;
  for (; now < 10000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.5F, engine.speed());
  f.config.tempoSpeed.enabled = false;
  engine.engine->setConfig(f.config);
  for (; now < 20000; now += 25) engine.update(now, source.update(now));
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.0F, engine.speed());
}

// One fixture that shows a gradient from black to red and back.
struct BeatFixture : Fixture {
  SimulatedFeatures source;
  uint32_t now = 0;

  BeatFixture() {
    for (size_t i = 0; i < 3; ++i) {
      Scene& scene = scenes[i];
      scene.fadeMs = 0;
      scene.gradientCount = 1;
      scene.gradients[0].colorCount = 2;
      scene.gradients[0].colors[1].red = kFullValue;
      scene.gradients[0].beatsPerColor = 1;
      scene.targets[0].gradient = 0;
      scene.movements[0].beatsPerCycle = 4;
      scene.movements[0].center = {0.0F, 90.0F};
      scene.movements[0].width = 54.0F;  // 10 % of 540 degrees
    }
  }
  void run(TestEngine& engine, uint32_t durationMs) {
    for (const uint32_t end = now + durationMs; now != end; now += 5) {
      engine.update(now, source.update(now));
    }
  }
};

static int red(const TestEngine& engine) { return engine.states()[0].get(Capability::Red); }

static void test_colors_are_reached_on_the_beat_at_any_tempo() {
  BeatFixture f;
  TestEngine engine(f);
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
    TestEngine engine(f);
    engine.setBaseSpeed(3.0F);  // does not matter with a clear tempo
    engine.selectScene(0);
    const auto roundMs = static_cast<uint32_t>(4.0F * 60000.0F / bpm);
    f.run(engine, roundMs / 2 + 5);
    TEST_ASSERT_INT_WITHIN(100, 32768 - 6554, pan(engine));
    f.run(engine, roundMs / 2);
    TEST_ASSERT_INT_WITHIN(100, 32768 + 6554, pan(engine));
  }
}

static void test_effects_on_beats_continue_in_silence() {
  BeatFixture f;
  f.source.setSilence(true);
  TestEngine engine(f);
  engine.setBaseSpeed(2.0F);  // 2 * 120 BPM: a round takes one second
  engine.selectScene(0);
  f.run(engine, 505);
  TEST_ASSERT_INT_WITHIN(200, 32768 - 6554, pan(engine));
}

static void test_uncertain_music_keeps_the_last_tempo() {
  BeatFixture f;
  TestEngine engine(f);
  engine.selectScene(0);
  AudioFeatures features;
  features.silence = false;
  features.bpm = 180.0F;
  features.bpmConfidence = 1.0F;
  const auto run = [&] {
    for (int i = 0; i < 1000; ++i) engine.update(f.now += 25, features);
  };
  run();
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.5F, engine.speed());
  features.bpm = features.bpmConfidence = 0.0F;  // a break without a beat
  run();
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.5F, engine.speed());
  TEST_ASSERT_EQUAL_FLOAT(180.0F, engine.tempo().bpm);
  features.silence = true;
  run();
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.0F, engine.speed());
  features.silence = false;  // other music, whose tempo is not known yet
  run();
  TEST_ASSERT_FLOAT_WITHIN(0.01F, 1.0F, engine.speed());
}

static void test_effects_on_beats_do_not_jump() {
  BeatFixture f;
  TestEngine engine(f);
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
  TestEngine engine(f);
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
  TestEngine engine(f);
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
  TestEngine engine(f);
  engine.setBaseSpeed(0.0F);
  engine.selectScene(0);
  f.run(engine, 900);
  TEST_ASSERT_TRUE(engine.isFading());
  f.run(engine, 200);
  TEST_ASSERT_FALSE(engine.isFading());
}

static void test_update_does_not_allocate() {
  BeatFixture f;
  TestEngine engine(f);
  SimulatedFeatures source;
  engine.selectScene(0);
  ::operator delete(::operator new(1));
  TEST_ASSERT_GREATER_THAN_INT(0, allocations);  // the counter works
  const int before = allocations;
  for (uint32_t now = 0; now < 20000; now += 25) engine.update(now, source.update(now));
  engine.edited(0);
  engine.selectScene(1);
  engine.update(20000, source.update(20000));
  engine.clear(ScenePart::Color);
  engine.update(20025, source.update(20025));
  TEST_ASSERT_EQUAL_INT(before, allocations);
}

// --- Fades ---

// A scene without effects for all parts.
static void makeStatic(Scene& scene, uint16_t dimmerValue, uint32_t fadeMs, uint16_t gobo = 0) {
  scene.targets[0].movement = SceneTarget::kNone;
  scene.targets[0].base.set(Capability::Dimmer, dimmerValue).set(Capability::Gobo, gobo);
  scene.fadeMs = fadeMs;
}

static uint16_t value(const TestEngine& engine, Capability capability, size_t fixture = 0) {
  return engine.states()[fixture].get(capability);
}

static void test_scene_without_fade_starts_at_once() {
  Fixture f;
  makeStatic(f.scenes[0], 60000, 0);
  TestEngine engine(f);
  engine.selectScene(0);
  TEST_ASSERT_FALSE(engine.isFading());
  engine.update(0);
  TEST_ASSERT_EQUAL_UINT16(60000, value(engine, Capability::Dimmer));
}

static void test_discrete_values_switch_in_the_middle() {
  Fixture f;
  makeStatic(f.scenes[0], 0, 0, 10);
  makeStatic(f.scenes[1], 0, 1000, 200);
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  engine.selectScene(1);
  engine.update(499);
  TEST_ASSERT_EQUAL_UINT16(10, value(engine, Capability::Gobo));
  engine.update(500);
  TEST_ASSERT_EQUAL_UINT16(200, value(engine, Capability::Gobo));
}

static void test_fade_covers_the_full_16_bit_range() {
  Fixture f;
  makeStatic(f.scenes[0], 65535, 0);
  makeStatic(f.scenes[1], 0, 1000);
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  engine.selectScene(1);
  engine.update(250);
  TEST_ASSERT_UINT16_WITHIN(1, 49151, value(engine, Capability::Dimmer));
  engine.update(249);  // the time runs almost once around
  TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Dimmer));
  TEST_ASSERT_FALSE(engine.isFading());
}

static void test_very_long_fade_does_not_overflow() {
  Fixture f;
  makeStatic(f.scenes[0], 65535, 0xFFFFFFFFU);
  TestEngine engine(f);
  engine.update(0);
  engine.selectScene(0);
  engine.update(0x80000000U);
  TEST_ASSERT_UINT16_WITHIN(1, 32768, value(engine, Capability::Dimmer));
}

// Someone edits the show, and the engine cannot read it at the moment.
static void test_playing_scene_does_not_depend_on_the_show() {
  Fixture f;
  f.scenes[0].fadeMs = 0;
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  f.scenes[0] = Scene();
  f.show->patch.remove(0);
  engine.update(2500);
  TEST_ASSERT_EQUAL_HEX8(0x40, dimmer(engine));
  TEST_ASSERT_INT_WITHIN(5, 32768, pan(engine));  // a quarter of the circle
}

constexpr Capability kContinuous[] = {Capability::Dimmer, Capability::Red, Capability::Green,
                                      Capability::Pan, Capability::Tilt};

// Scenes start and interrupt each other at any time, also in parts. Nothing may
// jump.
static void test_scene_changes_never_jump() {
  BeatFixture f;
  for (size_t i = 0; i < 3; ++i) {
    Scene& scene = f.scenes[i];
    scene.fadeMs = 1000;
    scene.gradients[0].beatsPerColor = 0;
    scene.gradients[0].cyclesPerSecond = 0.2F;
    scene.movements[0].beatsPerCycle = 0;
    scene.movements[0].cyclesPerSecond = 0.2F * static_cast<float>(i);
  }
  f.scenes[1].control(ScenePart::Color, false);
  f.scenes[2].control(ScenePart::Brightness, false);
  f.scenes[2].movements[0].center = {120.0F, 70.0F};
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  engine.update(3000);
  FixtureState last = engine.states()[0];
  uint32_t now = 3000;
  for (int frame = 1; frame < 4000; ++frame) {
    if (frame % 33 == 0) {
      // 33 frames are 825 ms: every fade is interrupted before it ends.
      const int step = frame / 33 * 7 % 11;
      if (step < 3) {
        engine.selectScene(static_cast<size_t>(step));
      } else if (step < 6) {
        engine.clear(static_cast<ScenePart>(step - 3));
      } else if (step < 9) {
        engine.edited(static_cast<size_t>(step - 6));
      }
    }
    engine.update(now += 25);
    // Without brightness, the color is black, and it turns white before the
    // light can be seen.
    const bool isVisible = last.get(Capability::Dimmer) > 0;
    for (const Capability c : kContinuous) {
      if (!isVisible && (c == Capability::Red || c == Capability::Green)) continue;
      const int change = std::abs(int{value(engine, c)} - int{last.get(c)});
      TEST_ASSERT_LESS_THAN_INT(4000, change);  // fade 1639 plus fastest effect
    }
    last = engine.states()[0];
  }
}

// --- Layers ---

static const FixtureProfile kRgb = [] {
  FixtureProfile profile;
  profile.footprint = 6;
  profile.mappingCount = 6;
  constexpr Capability kChannels[] = {Capability::Dimmer, Capability::Red, Capability::Green,
                                      Capability::Blue, Capability::Pan, Capability::Gobo};
  for (uint16_t i = 0; i < 6; ++i) profile.mappings[i] = {kChannels[i], i};
  return profile;
}();

// Two pairs of RGB heads and separate scenes for color, brightness, movement and
// beam, two of each. Each effect is different.
struct LayerFixture : Fixture {
  enum : size_t { kRed, kBlue, kPulse, kWave, kCircle, kLine, kStars, kRings };

  LayerFixture() {
    show->patch.remove(0);
    lastFixtureId = 0;
    show->sceneCount = 8;
    for (size_t g = 0; g < 2; ++g) {
      show->groupInfo[g].id = static_cast<uint32_t>(g + 1);
      for (size_t i = 0; i < 2; ++i) {
        show->groups[g].add(addFixture(kRgb, static_cast<uint32_t>(1 + 10 * (2 * g + i))));
      }
    }
    show->groupCount = 2;
    for (size_t i = 0; i < 8; ++i) {
      Scene& scene = scenes[i];
      scene = Scene();
      show->sceneInfo[i] = {static_cast<uint32_t>(i + 1), 1};
      scene.control(static_cast<ScenePart>(i / 2));
      scene.fadeMs = 1000;
      scene.targetCount = 2;
      const float speed = i % 2 == 0 ? 0.3F : 0.4F;
      scene.gradientCount = scene.dimmerCount = scene.movementCount = 1;
      scene.gradients[0].colorCount = 2;
      scene.gradients[0].cyclesPerSecond = speed;
      scene.gradients[0].spread = Spread::Row;
      scene.dimmers[0].cyclesPerSecond = speed;
      scene.dimmers[0].spread = Spread::Alternate;
      scene.movements[0].cyclesPerSecond = speed;
      for (size_t g = 0; g < 2; ++g) {
        SceneTarget& target = scene.targets[g];
        target.isGroup = true;
        target.id = static_cast<uint32_t>(g + 1);
        target.base.set(Capability::Dimmer, kFullValue);
        target.gradient = target.dimmer = target.movement = 0;
      }
    }
    scenes[kRed].gradients[0].colors[0].red = kFullValue;
    scenes[kBlue].gradients[0].colors[0].blue = kFullValue;
    scenes[kWave].dimmers[0].shape = DimmerShape::Triangle;
    scenes[kLine].movements[0].shape = MovementShape::Line;
    for (size_t g = 0; g < 2; ++g) {
      scenes[kStars].targets[g].choose(Capability::Gobo, 20);
      scenes[kRings].targets[g].choose(Capability::Gobo, 30);
    }
  }
};

static void expectSamePart(ScenePart part, const TestEngine& a, const TestEngine& b) {
  for (size_t i = 0; i < 4; ++i) {
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      if (partOf(capability) != part) continue;
      TEST_ASSERT_EQUAL_UINT16(value(a, capability, i), value(b, capability, i));
    }
  }
}

// The reason for all this: another movement, but the light does not notice.
static void test_swapping_one_part_does_not_affect_the_others() {
  using F = LayerFixture;
  for (size_t swapped = 0; swapped < kScenePartCount; ++swapped) {
    LayerFixture f;
    TestEngine engine(f);
    TestEngine reference(f);
    for (const size_t scene : {F::kRed, F::kPulse, F::kCircle, F::kStars}) {
      engine.selectScene(scene);
      reference.selectScene(scene);
    }
    for (uint32_t now = 0; now <= 8000; now += 25) {
      if (now == 2000) engine.selectScene(swapped * 2 + 1);
      if (now == 2500) engine.selectScene(swapped * 2);  // during the fade
      if (now == 2700) engine.selectScene(swapped * 2 + 1);
      if (now == 5000 && swapped == 2) engine.clear(ScenePart::Movement);
      engine.update(now);
      reference.update(now);
      for (size_t part = 0; part < kScenePartCount; ++part) {
        if (part != swapped) expectSamePart(static_cast<ScenePart>(part), reference, engine);
      }
    }
    TEST_ASSERT_FALSE(engine.universe().get(0) == reference.universe().get(0) &&
                      engine.universe().get(1) == reference.universe().get(1) &&
                      engine.universe().get(3) == reference.universe().get(3) &&
                      engine.universe().get(4) == reference.universe().get(4) &&
                      engine.universe().get(5) == reference.universe().get(5));
  }
}

static void test_groups_can_show_different_scenes() {
  using F = LayerFixture;
  LayerFixture f;
  TestEngine engine(f);
  engine.selectScene(F::kRed);
  startScene(engine.layers, *f.show, F::kBlue, 1);
  engine.engine->sync(*f.show, engine.layers, false);
  uint32_t now = 0;
  int blueInFirst = 0;
  int redInSecond = 0;
  int light[2] = {};
  for (; now < 6000; now += 25) {
    engine.update(now);
    if (now < 1000) continue;
    blueInFirst += value(engine, Capability::Blue, 0) + value(engine, Capability::Blue, 1);
    redInSecond += value(engine, Capability::Red, 2) + value(engine, Capability::Red, 3);
    light[0] += value(engine, Capability::Red, 0) >> 8;
    light[1] += value(engine, Capability::Blue, 2) >> 8;
  }
  TEST_ASSERT_EQUAL_INT(0, blueInFirst);
  TEST_ASSERT_EQUAL_INT(0, redInSecond);
  TEST_ASSERT_GREATER_THAN_INT(1000, light[0]);
  TEST_ASSERT_GREATER_THAN_INT(1000, light[1]);

  // A group that joins later is in sync with the one that is running.
  startScene(engine.layers, *f.show, F::kRed, 1);
  engine.engine->sync(*f.show, engine.layers, false);
  TestEngine reference(f);
  reference.selectScene(F::kRed);
  for (uint32_t time = 0; time < now; time += 25) reference.update(time);
  for (const uint32_t end = now + 2000; now < end; now += 25) {
    engine.update(now);
    reference.update(now);
  }
  expectSamePart(ScenePart::Color, reference, engine);
}

static void runTo(TestEngine& engine, uint32_t& now, uint32_t end) {
  while (now < end) engine.update(now += 25);
}

static void test_missing_parts_have_defaults() {
  using F = LayerFixture;
  LayerFixture f;
  f.scenes[F::kPulse].targets[0].dimmer = f.scenes[F::kPulse].targets[1].dimmer = -1;
  TestEngine engine(f);
  uint32_t now = 0;
  // Only a brightness: white and centered.
  engine.selectScene(F::kPulse);
  engine.update(0);
  TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Dimmer));
  runTo(engine, now, 2000);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, Capability::Dimmer));
  for (const Capability c : {Capability::Red, Capability::Green, Capability::Blue}) {
    TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, c));
  }
  TEST_ASSERT_EQUAL_UINT16(kCenterValue, value(engine, Capability::Pan));

  // Only a color: fully lit.
  TestEngine other(f);
  now = 0;
  other.selectScene(F::kRed);
  other.update(0);
  TEST_ASSERT_EQUAL_UINT16(0, value(other, Capability::Dimmer));
  runTo(other, now, 500);
  TEST_ASSERT_EQUAL_UINT16(32767, value(other, Capability::Dimmer));
  runTo(other, now, 2000);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(other, Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(0, value(other, Capability::Green));
  // The color ends: the light fades out and does not turn white.
  other.clear(ScenePart::Color);
  runTo(other, now, 2500);
  TEST_ASSERT_UINT16_WITHIN(2, 32768, value(other, Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(0, value(other, Capability::Green));
  runTo(other, now, 4000);
  TEST_ASSERT_EQUAL_UINT16(0, value(other, Capability::Dimmer));
}

// "Off" stays off until someone starts a brightness.
static void test_off_is_dark_even_with_a_color() {
  using F = LayerFixture;
  LayerFixture f;
  f.scenes[F::kPulse].targets[0].dimmer = f.scenes[F::kPulse].targets[1].dimmer = -1;
  TestEngine engine(f);
  uint32_t now = 0;
  engine.selectScene(F::kRed);
  engine.update(0);
  runTo(engine, now, 2000);
  engine.clear(ScenePart::Brightness);
  runTo(engine, now, 2500);
  TEST_ASSERT_UINT16_WITHIN(2, 32768, value(engine, Capability::Dimmer));
  runTo(engine, now, 3000);
  TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Dimmer));
  engine.selectScene(F::kBlue);
  engine.showChanged();
  for (; now < 6000; now += 25) {
    engine.update(now);
    TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Dimmer));
  }
  engine.selectScene(F::kPulse);
  runTo(engine, now, 8000);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, Capability::Dimmer));
}

static FixtureProfile profileOf(std::initializer_list<Capability> capabilities) {
  FixtureProfile profile;
  for (const Capability c : capabilities) {
    profile.mappings[profile.mappingCount++] = {c, profile.footprint++};
  }
  return profile;
}

// The best that a fixture without a color can do.
static void test_white_depends_on_the_fixture() {
  Fixture f;
  const size_t rgbw = f.addFixture(
      profileOf({Capability::Red, Capability::Green, Capability::Blue, Capability::White}), 1);
  const size_t rgba = f.addFixture(
      profileOf({Capability::Red, Capability::Green, Capability::Blue, Capability::Amber}), 11);
  const size_t uv = f.addFixture(profileOf({Capability::Uv}), 21);
  const size_t shutter = f.addFixture(profileOf({Capability::Shutter, Capability::Gobo}), 31);
  Scene& scene = f.scenes[0];
  scene.fadeMs = 0;
  scene.control(ScenePart::Color, false);
  scene.targetCount = 5;
  for (size_t i = 1; i < 5; ++i) {
    scene.targets[i].id = static_cast<uint32_t>(i + 1);
    scene.targets[i].base.set(Capability::Dimmer, kFullValue);
  }
  TestEngine engine(f);
  const auto at = [&](uint32_t address) { return engine.universe().get(address - 1); };
  engine.update(0);
  TEST_ASSERT_EQUAL_UINT8(0, at(31));  // only the shutter can stop the light
  engine.selectScene(0);
  engine.update(25);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, Capability::White, rgbw));
  TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Red, rgbw));
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, Capability::Red, rgba));
  TEST_ASSERT_EQUAL_UINT16(0, value(engine, Capability::Amber, rgba));
  TEST_ASSERT_EQUAL_UINT16(kFullValue, value(engine, Capability::Uv, uv));
  TEST_ASSERT_EQUAL_UINT16(1, value(engine, Capability::Shutter, shutter));
  TEST_ASSERT_EQUAL_UINT8(255, at(4));
  TEST_ASSERT_EQUAL_UINT8(255, at(11));
  TEST_ASSERT_EQUAL_UINT8(255, at(21));
  TEST_ASSERT_EQUAL_UINT8(255, at(31));
  engine.clear(ScenePart::Brightness);
  engine.update(50);
  engine.update(2000);
  for (const uint32_t address : {1U, 4U, 11U, 21U, 31U}) TEST_ASSERT_EQUAL_UINT8(0, at(address));
}

static FixtureProfile filtersWith(std::initializer_list<Capability> others) {
  FixtureProfile profile = profileOf({Capability::Red, Capability::Green, Capability::Blue});
  for (size_t i = 0; i < 3; ++i) profile.mappings[i].isFilter = true;
  for (const Capability c : others) {
    profile.mappings[profile.mappingCount++] = {c, profile.footprint++};
  }
  return profile;
}

// Cyan, magenta and yellow are the channels 1 to 3.
static void test_filters_only_move_for_a_reason() {
  Fixture f;
  f.addFixture(filtersWith({Capability::Dimmer}), 1);
  Scene& color = f.scenes[0];
  color.fadeMs = 0;
  color.control(ScenePart::Brightness, false);
  color.control(ScenePart::Movement, false);
  color.targets[0].id = 2;
  color.targets[0].movement = -1;
  color.targets[0].base.set(Capability::Red, kFullValue);
  TestEngine engine(f);
  const auto expect = [&](uint8_t cyan, uint8_t magenta, uint8_t yellow, uint8_t light) {
    const uint8_t expected[] = {cyan, magenta, yellow, light};
    for (size_t i = 0; i < 4; ++i) {
      TEST_ASSERT_EQUAL_UINT8(expected[i], engine.universe().get(i));
    }
  };
  uint32_t now = 0;
  engine.update(now);
  expect(0, 0, 0, 0);  // open in the dark
  engine.selectScene(0);
  runTo(engine, now, 100);
  expect(0, 255, 255, 255);
  engine.setBlackout(true);
  runTo(engine, now, 200);
  expect(0, 255, 255, 0);
  engine.setBlackout(false);
  engine.setMaster(0.0F);
  runTo(engine, now, 300);
  expect(0, 255, 255, 0);
  engine.setMaster(1.0F);
  // The color ends: the light fades out and does not turn white.
  engine.clear(ScenePart::Color);
  runTo(engine, now, 1275);
  TEST_ASSERT_GREATER_THAN_UINT8(0, engine.universe().get(3));
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(1));
  runTo(engine, now, 1400);
  expect(0, 0, 0, 0);
}

static void test_filters_turn_white_for_a_brightness() {
  Fixture f;
  f.addFixture(filtersWith({Capability::Dimmer}), 1);
  Scene& bright = f.scenes[0];
  bright.fadeMs = 0;
  bright.control(ScenePart::Color, false);
  bright.targets[0].id = 2;
  bright.targets[0].movement = -1;
  bright.targets[0].base.set(Capability::Dimmer, kFullValue);
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(0));
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(3));
}

static void test_filters_without_a_dimmer_get_dark() {
  Fixture f;
  f.addFixture(filtersWith({Capability::Shutter}), 1);
  f.addFixture(filtersWith({}), 11);
  TestEngine engine(f);
  engine.update(0);
  const auto at = [&](uint32_t address) { return engine.universe().get(address - 1); };
  TEST_ASSERT_EQUAL_UINT8(0, at(4));  // the shutter stops the light
  TEST_ASSERT_EQUAL_UINT8(0, at(1));  // so the filters stay open
  for (const uint32_t address : {11U, 12U, 13U}) TEST_ASSERT_EQUAL_UINT8(255, at(address));
}

// Darkness and scenes for other parts do not change the beam.
static void test_beam_stays_at_rest() {
  Fixture f;
  FixtureProfile head = profileOf({Capability::Dimmer, Capability::Zoom, Capability::Iris,
                                   Capability::GoboRotation, Capability::ColorTemperature});
  head.beam[Capability::Zoom].rest = kFullValue;
  head.beam[Capability::GoboRotation].stop = 191;
  head.beam[Capability::ColorTemperature].rest = 0;
  f.addFixture(head, 1);
  Scene& bright = f.scenes[0];
  bright.targets[0].id = 2;
  bright.targets[0].movement = -1;
  bright.targets[0].base.set(Capability::Dimmer, kFullValue);
  TestEngine engine(f);
  const auto expect = [&](uint8_t light) {
    const uint8_t expected[] = {light, 255, 0, 191, 255};
    for (size_t i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_UINT8(expected[i], engine.universe().get(i));
  };
  uint32_t now = 0;
  engine.update(now);
  expect(0);
  engine.selectScene(0);
  runTo(engine, now, 5000);
  expect(255);
  engine.setBlackout(true);
  runTo(engine, now, 5100);
  expect(0);
}

// What a scene does not choose stays in the normal position of each fixture.
static void test_scenes_control_the_beam() {
  Fixture f;
  FixtureProfile head =
      profileOf({Capability::Zoom, Capability::Focus, Capability::Prism, Capability::Gobo,
                 Capability::GoboRotation, Capability::ColorTemperature});
  head.beam[Capability::Zoom].rest = 0;
  head.beam[Capability::Focus].rest = kFullValue;
  head.beam[Capability::GoboRotation].stop = 191;
  f.addFixture(head, 1);
  Scene& beam = f.scenes[0];
  beam = Scene();
  beam.name.set("Stars");
  beam.control(ScenePart::Beam);
  beam.fadeMs = 1000;
  beam.targetCount = 1;
  beam.targets[0].id = 2;
  beam.targets[0]
      .choose(Capability::Zoom, kFullValue)
      .choose(Capability::Prism, 1)
      .choose(Capability::Gobo, 40)
      .choose(Capability::GoboRotation, kFullValue)
      .choose(Capability::ColorTemperature, 0);  // belongs to the color
  TestEngine engine(f);
  const auto expect = [&](std::initializer_list<int> values) {
    size_t i = 0;
    for (const int value : values) TEST_ASSERT_EQUAL_UINT8(value, engine.universe().get(i++));
  };
  uint32_t now = 0;
  engine.update(now);
  expect({0, 255, 0, 0, 191, 0});
  engine.selectScene(0);
  runTo(engine, now, 400);
  // Zoom fades, the prism and the gobo switch in the middle.
  const uint8_t zoom = engine.universe().get(0);
  TEST_ASSERT_TRUE(zoom > 50 && zoom < 128);
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(2));
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(3));
  runTo(engine, now, 700);
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(2));
  TEST_ASSERT_EQUAL_UINT8(40, engine.universe().get(3));
  runTo(engine, now, 1100);
  expect({255, 255, 255, 40, 255, 0});
  engine.setBlackout(true);
  runTo(engine, now, 1200);
  expect({255, 255, 255, 40, 255, 0});
  engine.clear(ScenePart::Beam);
  runTo(engine, now, 5000);
  expect({0, 255, 0, 0, 191, 0});
}

static void test_gobos_have_the_same_name_but_other_values() {
  Fixture f;
  const auto lightWith = [](std::initializer_list<std::pair<const char*, uint8_t>> gobos) {
    FixtureProfile profile = profileOf({Capability::Gobo});
    for (const auto& [name, value] : gobos) {
      Gobo& gobo = profile.gobos[profile.goboCount++];
      gobo.name.set(name);
      gobo.value = value;
    }
    return profile;
  };
  f.addFixture(lightWith({{"Open", 5}, {"Stars", 40}}), 1);
  f.addFixture(lightWith({{"Stars", 200}, {"Rings", 90}}), 2);
  f.addFixture(lightWith({{"Rings", 70}}), 3);  // has no stars
  Scene& scene = f.scenes[0];
  scene = Scene();
  scene.control(ScenePart::Beam);
  scene.fadeMs = 0;
  scene.targetCount = 3;
  Name stars;
  stars.set("Stars");
  for (uint32_t i = 0; i < 3; ++i) {
    scene.targets[i].id = i + 2;
    scene.chooseGobo(scene.targets[i], stars);
  }
  TestEngine engine(f);
  uint32_t now = 0;
  engine.update(now);
  engine.selectScene(0);
  runTo(engine, now, 100);
  TEST_ASSERT_EQUAL_UINT8(40, engine.universe().get(0));
  TEST_ASSERT_EQUAL_UINT8(200, engine.universe().get(1));
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(2));
  scene.targets[0].choose(Capability::Gobo, 77);  // a number replaces the name
  TEST_ASSERT_EQUAL_INT8(SceneTarget::kNone, scene.targets[0].gobo);
}

static void test_color_temperature_belongs_to_the_color() {
  Fixture f;
  FixtureProfile light = profileOf({Capability::Dimmer, Capability::ColorTemperature});
  light.beam[Capability::ColorTemperature] = {0, 255, 0, kFullValue};
  f.addFixture(light, 1);
  f.addFixture(light, 11);
  Scene& warm = f.scenes[0];
  warm = Scene();
  warm.name.set("Warm");
  warm.control(ScenePart::Color);
  warm.fadeMs = 0;
  warm.targetCount = 2;
  warm.targets[0].id = 2;
  warm.targets[0].choose(Capability::ColorTemperature, 0);
  warm.targets[1].id = 3;
  TestEngine engine(f);
  engine.selectScene(0);
  engine.update(0);
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(0));  // a color turns on the light
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(1));
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(11));  // not chosen
}

// Counts flashes of a fixture whose color and brightness come from two scenes.
static void test_flash_limit_covers_several_scenes() {
  using F = LayerFixture;
  for (const bool beats : {false, true}) {
    LayerFixture f;
    f.config.maxFlashHz = 2.0F;
    for (const size_t i : {F::kRed, F::kBlue}) {
      f.scenes[i].gradients[0].colors[0] = {kFullValue, 0, 0};
      f.scenes[i].gradients[0].cyclesPerSecond = 5.0F;
      f.scenes[i].gradients[0].beatsPerColor = beats ? 1 : 0;
    }
    f.scenes[F::kPulse].dimmers[0].shape = DimmerShape::Pulse;
    f.scenes[F::kPulse].dimmers[0].cyclesPerSecond = 4.3F;
    f.scenes[F::kPulse].dimmers[0].beatsPerCycle = beats ? 1 : 0;
    TestEngine engine(f);
    SimulatedFeatures source;
    source.setBpm(240.0F);
    engine.setBaseSpeed(4.0F);
    engine.selectScene(F::kRed);
    engine.selectScene(F::kPulse);
    int flashes = 0;
    bool wasBright = true;
    for (uint32_t now = 0; now < 20000; now += 5) {
      if (now % 5000 == 4000) engine.selectScene(now % 10000 == 4000 ? F::kBlue : F::kRed);
      engine.update(now, source.update(now));
      const float light = static_cast<float>(value(engine, Capability::Dimmer)) / 65535.0F *
                          static_cast<float>(value(engine, Capability::Red)) / 65535.0F;
      const bool bright = light > 0.5F;
      if (bright && !wasBright) ++flashes;
      wasBright = bright;
    }
    TEST_ASSERT_GREATER_THAN_INT(3, flashes);
    TEST_ASSERT_LESS_OR_EQUAL_INT(41, flashes);
  }
}

// Color, brightness and iris come from three scenes and get a third each.
static void test_flash_limit_covers_the_iris() {
  Show show;
  FixtureProfile spot;
  spot.footprint = 3;
  spot.mappingCount = 3;
  spot.mappings[0] = {Capability::Dimmer, 0};
  spot.mappings[1] = {Capability::Red, 1};
  spot.mappings[2] = {Capability::Iris, 2};
  TEST_ASSERT_TRUE(show.patch.add(spot, *DmxAddress::fromNumber(1)) == PatchResult::Ok);
  show.fixtures[0].id = 1;
  show.config.maxFlashHz = 3.0F;
  constexpr ScenePart kFlashing[] = {ScenePart::Color, ScenePart::Brightness, ScenePart::Beam};
  LayerTable layers;
  for (const ScenePart part : kFlashing) {
    Scene& scene = show.scenes[show.sceneCount];
    show.sceneInfo[show.sceneCount] = {static_cast<uint32_t>(show.sceneCount + 1), 1};
    scene.control(part);
    scene.fadeMs = 0;
    scene.targetCount = 1;
    scene.targets[0].id = 1;
    layers.set(0, part, static_cast<uint32_t>(++show.sceneCount));
  }
  show.scenes[0].gradientCount = 1;
  show.scenes[0].gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 0, 0}};
  show.scenes[0].gradients[0].colorCount = 2;
  show.scenes[0].gradients[0].cyclesPerSecond = 5.0F;
  show.scenes[0].targets[0].gradient = 0;
  show.scenes[1].dimmerCount = 1;
  show.scenes[1].dimmers[0].shape = DimmerShape::RampDown;
  show.scenes[1].dimmers[0].cyclesPerSecond = 5.0F;
  show.scenes[1].targets[0].dimmer = 0;
  show.scenes[1].targets[0].base.set(Capability::Dimmer, kFullValue);
  show.scenes[2].beamCount = 1;
  show.scenes[2].beams[0].capability = Capability::Iris;
  show.scenes[2].beams[0].shape = DimmerShape::RampDown;
  show.scenes[2].beams[0].cyclesPerSecond = 5.0F;

  auto engine = std::make_unique<Engine>(show.config);
  const auto show250Ms = [&] {
    engine->update(0, {});
    engine->sync(show, layers, true);
    engine->update(0, {});
    engine->update(250, {});
    return engine->states()[0];
  };
  FixtureState state = show250Ms();  // at 1 Hz
  TEST_ASSERT_UINT16_WITHIN(2, 32768, state.get(Capability::Red));
  TEST_ASSERT_UINT16_WITHIN(2, 49151, state.get(Capability::Dimmer));
  TEST_ASSERT_UINT16_WITHIN(2, 49151, state.get(Capability::Iris));
  layers.set(0, ScenePart::Color, LayerTable::kNone);
  engine = std::make_unique<Engine>(show.config);
  state = show250Ms();  // at 1.5 Hz
  TEST_ASSERT_UINT16_WITHIN(2, 40959, state.get(Capability::Dimmer));
  TEST_ASSERT_UINT16_WITHIN(2, 40959, state.get(Capability::Iris));
}

// The rest of the light must not notice when a scene is edited.
static void test_edits_only_affect_their_own_layers() {
  using F = LayerFixture;
  LayerFixture f;
  TestEngine engine(f);
  TestEngine reference(f);
  for (const size_t scene : {F::kRed, F::kPulse, F::kCircle}) {
    engine.selectScene(scene);
    reference.selectScene(scene);
  }
  for (uint32_t now = 0; now <= 6000; now += 25) {
    if (now == 2000) {
      f.scenes[F::kCircle].movements[0].width = 1.0F;
      engine.edited(F::kCircle);
    }
    if (now == 2100) engine.selectScene(F::kLine);
    if (now == 2500) {  // it is still visible during the fade
      f.scenes[F::kCircle].movements[0].width = 35.0F;
      engine.edited(F::kCircle);
    }
    if (now == 2600) {  // the fade continues from the deleted scene
      removeScene(*f.show, F::kCircle);
      engine.showChanged();
    }
    if (now == 4000) {
      f.show->groups[0].name.set("Renamed");
      engine.showChanged();
      TEST_ASSERT_FALSE(engine.isFading());
    }
    const int before = value(engine, Capability::Pan);
    engine.update(now);
    reference.update(now);
    if (now > 0) TEST_ASSERT_INT_WITHIN(1500, before, value(engine, Capability::Pan));
    expectSamePart(ScenePart::Color, reference, engine);
    expectSamePart(ScenePart::Brightness, reference, engine);
  }
}

// The index of a deleted fixture is used again, even within one frame.
static void test_new_fixture_does_not_take_over_old_layers() {
  using F = LayerFixture;
  LayerFixture f;
  TestEngine engine(f);
  engine.selectScene(F::kRed);
  uint32_t now = 0;
  engine.update(0);
  runTo(engine, now, 2000);
  TEST_ASSERT_EQUAL_UINT8(255, engine.universe().get(0));
  f.show->groups[0].remove(0);
  f.show->patch.remove(0);
  TEST_ASSERT_EQUAL_size_t(0, f.addFixture(kRgb, 100));
  engine.showChanged();
  engine.update(now += 25);
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(0));
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(99));
  runTo(engine, now, 4000);
  TEST_ASSERT_EQUAL_UINT8(0, engine.universe().get(99));
}

// Every scene runs at the same time, and then they all change places. There are
// not enough players for all fades.
static void test_all_scenes_can_run_at_the_same_time() {
  Fixture f;
  while (f.show->patch.size() > 0) f.show->patch.remove(f.show->patch.size() - 1);
  f.lastFixtureId = 0;
  const FixtureProfile dimmerOnly = profileOf({Capability::Dimmer});
  for (uint32_t i = 0; i < kMaxFixtures; ++i) f.addFixture(dimmerOnly, i + 1);
  f.show->sceneCount = kMaxScenes;
  for (size_t i = 0; i < kMaxScenes; ++i) {
    f.show->sceneInfo[i] = {static_cast<uint32_t>(i + 1), 1};
    Scene& scene = f.scenes[i];
    scene = Scene();
    scene.control(ScenePart::Brightness);
    scene.fadeMs = 1000;
    scene.targetCount = 1;
    scene.targets[0].id = static_cast<uint32_t>(i + 1);
    scene.targets[0].base.set(Capability::Dimmer, static_cast<uint16_t>((i + 1) << 8));
  }
  TestEngine engine(f);
  uint32_t now = 0;
  for (size_t i = 0; i < kMaxScenes; ++i) engine.selectScene(i);
  engine.update(0);
  runTo(engine, now, 1000);
  for (size_t i = 0; i < kMaxScenes; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 1, engine.universe().get(i));
  }
  // New scenes with new ids take the places of all others at once.
  for (size_t i = 0; i < kMaxScenes; ++i) {
    f.show->sceneInfo[i].id += 1000;
    f.scenes[i].targets[0].base.set(Capability::Dimmer, static_cast<uint16_t>((101 + i) << 8));
  }
  cleanLayers(engine.layers, *f.show);
  for (size_t i = 0; i < kMaxScenes; ++i) startScene(engine.layers, *f.show, i);
  engine.engine->sync(*f.show, engine.layers, true);
  runTo(engine, now, 1500);
  for (size_t i = 0; i < kMaxScenes; ++i) {
    TEST_ASSERT_UINT8_WITHIN(1, i + 51, engine.universe().get(i));
  }
  runTo(engine, now, 2100);
  for (size_t i = 0; i < kMaxScenes; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 101, engine.universe().get(i));
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_engine_is_dark_without_a_scene);
  RUN_TEST(test_used_channels_only_depend_on_the_patch);
  RUN_TEST(test_engine_ignores_unknown_scenes);
  RUN_TEST(test_engine_fades_to_the_selected_scene);
  RUN_TEST(test_effects_can_ignore_the_tempo);
  RUN_TEST(test_base_speed_and_tempo_are_combined);
  RUN_TEST(test_movement_continues_across_the_time_overflow);
  RUN_TEST(test_movement_does_not_jump_while_music_and_speed_change);
  RUN_TEST(test_master_scales_the_brightness_only);
  RUN_TEST(test_fixed_channels_never_change);
  RUN_TEST(test_dimmer_never_leaves_its_range);
  RUN_TEST(test_sections_are_controlled_separately);
  RUN_TEST(test_blackout_is_immediate_and_keeps_moving);
  RUN_TEST(test_removed_scenes);
  RUN_TEST(test_edited_scene_does_not_jump);
  RUN_TEST(test_moved_fixture_leaves_no_values_behind);
  RUN_TEST(test_config_can_change);
  RUN_TEST(test_colors_are_reached_on_the_beat_at_any_tempo);
  RUN_TEST(test_movement_takes_the_chosen_number_of_beats);
  RUN_TEST(test_effects_on_beats_continue_in_silence);
  RUN_TEST(test_uncertain_music_keeps_the_last_tempo);
  RUN_TEST(test_effects_on_beats_do_not_jump);
  RUN_TEST(test_flash_limit_applies_to_beats);
  RUN_TEST(test_fade_in_beats_ends_on_a_beat);
  RUN_TEST(test_fade_in_beats_ends_without_music);
  RUN_TEST(test_update_does_not_allocate);
  RUN_TEST(test_scene_without_fade_starts_at_once);
  RUN_TEST(test_discrete_values_switch_in_the_middle);
  RUN_TEST(test_fade_covers_the_full_16_bit_range);
  RUN_TEST(test_very_long_fade_does_not_overflow);
  RUN_TEST(test_playing_scene_does_not_depend_on_the_show);
  RUN_TEST(test_scene_changes_never_jump);
  RUN_TEST(test_swapping_one_part_does_not_affect_the_others);
  RUN_TEST(test_groups_can_show_different_scenes);
  RUN_TEST(test_missing_parts_have_defaults);
  RUN_TEST(test_off_is_dark_even_with_a_color);
  RUN_TEST(test_white_depends_on_the_fixture);
  RUN_TEST(test_filters_only_move_for_a_reason);
  RUN_TEST(test_filters_turn_white_for_a_brightness);
  RUN_TEST(test_filters_without_a_dimmer_get_dark);
  RUN_TEST(test_beam_stays_at_rest);
  RUN_TEST(test_scenes_control_the_beam);
  RUN_TEST(test_gobos_have_the_same_name_but_other_values);
  RUN_TEST(test_color_temperature_belongs_to_the_color);
  RUN_TEST(test_flash_limit_covers_several_scenes);
  RUN_TEST(test_flash_limit_covers_the_iris);
  RUN_TEST(test_edits_only_affect_their_own_layers);
  RUN_TEST(test_new_fixture_does_not_take_over_old_layers);
  RUN_TEST(test_all_scenes_can_run_at_the_same_time);
  return UNITY_END();
}

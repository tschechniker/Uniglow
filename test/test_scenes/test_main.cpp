// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>

#include "uniglow/player.h"
#include "uniglow/scenes.h"

using namespace uniglow;

constexpr float kFlashHz = 3.0F;
constexpr size_t kFixtures = 4;

// Four moving heads with the ids 1 to 4.
static std::unique_ptr<Show> show;

static FixtureProfile makeHead() {
  FixtureProfile profile;
  profile.footprint = 6;
  profile.mappingCount = 6;
  constexpr Capability kChannels[] = {Capability::Dimmer, Capability::Red, Capability::Green,
                                      Capability::Blue, Capability::Pan, Capability::Tilt};
  for (uint16_t i = 0; i < 6; ++i) profile.mappings[i] = {kChannels[i], i};
  return profile;
}

static void addFixture(const FixtureProfile& profile) {
  const size_t index = show->patch.size();
  const auto address = static_cast<uint32_t>(1 + index * 8);
  show->patch.add(profile, *DmxAddress::fromNumber(address));
  show->fixtures[index].id = static_cast<uint32_t>(index + 1);
}

static uint32_t addGroup(std::initializer_list<size_t> fixtures) {
  const size_t index = show->groupCount++;
  show->groupInfo[index].id = static_cast<uint32_t>(index + 101);
  for (const size_t fixture : fixtures) TEST_ASSERT_TRUE(show->groups[index].add(fixture));
  return show->groupInfo[index].id;
}

void setUp() {
  show = std::make_unique<Show>();
  for (size_t i = 0; i < kFixtures; ++i) addFixture(makeHead());
}
void tearDown() {}

static Scene& controlAll(Scene& scene) {
  scene.parts.fill(true);
  return scene;
}

// Runs one scene and shows all of its parts.
struct Player : ScenePlayer {
  void start(const Scene& scene, const BeatTime& time = {}) {
    SceneUses resolved;
    resolved.resolve(*show, scene);
    ScenePlayer::start({1, 1}, scene, resolved, time);
  }
  void advance(uint32_t elapsedMs, float speed, float maxFlashHz, const BeatTime& time = {}) {
    ScenePlayer::advance(elapsedMs, {speed, 1.0F}, maxFlashHz, time);
  }
  // As the engine does for color and brightness that are visible together.
  void share() {
    clearShares();
    for (size_t i = 0; i < kMaxFixtures; ++i) {
      if (!changesColor(i) || !changesBrightness(i)) continue;
      shareGradient(i);
      shareDimmer(i);
    }
  }
  FixtureState state(size_t fixture = 0) const {
    FixtureState result;
    for (size_t i = 0; i < kScenePartCount; ++i) {
      render(fixture, static_cast<ScenePart>(i), result);
    }
    return result;
  }
};

static Scene staticScene(uint16_t dimmer) {
  Scene scene;
  controlAll(scene);
  scene.targetCount = 1;
  scene.targets[0].id = 1;
  scene.targets[0].base.set(Capability::Dimmer, dimmer);
  return scene;
}

static Scene movingScene(float cyclesPerSecond) {
  Scene scene = staticScene(kFullValue);
  scene.movementCount = 1;
  scene.movements[0].cyclesPerSecond = cyclesPerSecond;
  scene.movements[0].center = {0.0F, 90.0F};
  scene.movements[0].width = 27.0F;   // 5 % of 540 degrees
  scene.movements[0].height = 27.0F;  // 10 % of 270 degrees
  scene.targets[0].movement = 0;
  scene.gradientCount = 1;
  scene.gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 65535, 0}};
  scene.gradients[0].colorCount = 2;
  scene.gradients[0].cyclesPerSecond = cyclesPerSecond;
  scene.targets[0].gradient = 0;
  return scene;
}

static void test_scene_validation() {
  const Scene valid = movingScene(1.0F);
  TEST_ASSERT_TRUE(valid.isValid());
  TEST_ASSERT_FALSE(Scene().isValid());  // controls nothing

  Scene scene = valid;
  scene.targetCount = 0;
  TEST_ASSERT_TRUE(scene.isValid());
  scene.targets[0].id = 0;
  scene.targetCount = 1;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.targets[0].gradient = 1;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.targets[0].movement = -2;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.gradients[0].colorCount = 0;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.movements[0].cyclesPerSecond = NAN;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.targetCount = 2;
  scene.targets[1].id = 1;  // the same fixture twice
  TEST_ASSERT_FALSE(scene.isValid());
  scene.targets[1].isGroup = true;  // a group may have the same id
  TEST_ASSERT_TRUE(scene.isValid());
  scene = valid;
  scene.targetCount = kMaxSceneTargets + 1;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.gradientCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = valid;
  scene.movementCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid());
}

static void test_player_combines_base_values_and_effects() {
  const Scene scene = movingScene(1.0F);
  Player player;
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  TEST_ASSERT_EQUAL_UINT16(kFullValue, player.state(0).get(Capability::Dimmer));
  TEST_ASSERT_EQUAL_UINT16(0, player.state(0).get(Capability::Red));
  TEST_ASSERT_EQUAL_UINT16(65535, player.state(0).get(Capability::Green));
  TEST_ASSERT_UINT16_WITHIN(1, 32768 - 3277, player.state(0).get(Capability::Pan));
  TEST_ASSERT_EQUAL_UINT16(0, player.state(1).get(Capability::Dimmer));  // not assigned
}

static void test_player_applies_speed_and_offsets() {
  Scene scene = movingScene(1.0F);
  scene.targetCount = 2;
  scene.targets[1] = scene.targets[0];
  scene.targets[1].id = 2;
  scene.targets[1].gradientOffset = 0x80000000U;
  scene.targets[1].movementOffset = 0x80000000U;
  Player player;
  player.start(scene);
  player.advance(250, 2.0F, kFlashHz);  // half a cycle
  TEST_ASSERT_EQUAL_UINT16(65535, player.state(0).get(Capability::Green));
  TEST_ASSERT_EQUAL_UINT16(65535, player.state(1).get(Capability::Red));
  TEST_ASSERT_UINT16_WITHIN(1, 32768 + 3277, player.state(1).get(Capability::Pan));
}

// Two heads show the same shape, although one of them turns less far.
static void test_player_uses_the_range_of_each_head() {
  FixtureProfile profile = show->patch.profile(1);
  profile.motion = {360, 180};
  TEST_ASSERT_TRUE(show->patch.set(1, profile, show->patch.address(1)) == PatchResult::Ok);
  Scene scene = movingScene(1.0F);
  scene.movements[0].center.tilt = 45.0F;
  scene.targetCount = 2;
  scene.targets[1] = scene.targets[0];
  scene.targets[1].id = 2;
  SceneUses uses;
  uses.resolve(*show, scene);
  Player player;
  player.start(scene);
  player.advance(100, 1.0F, kFlashHz);
  const auto degrees = [&](size_t fixture, Capability capability, float range) {
    const auto value = static_cast<float>(player.state(fixture).get(capability));
    return (value / 65535.0F - 0.5F) * range;
  };
  TEST_ASSERT_GREATER_THAN_FLOAT(10.0F, degrees(0, Capability::Pan, 540.0F));
  TEST_ASSERT_FLOAT_WITHIN(0.02F, degrees(0, Capability::Pan, 540.0F),
                           degrees(1, Capability::Pan, 360.0F));
  TEST_ASSERT_FLOAT_WITHIN(0.02F, degrees(0, Capability::Tilt, 270.0F),
                           degrees(1, Capability::Tilt, 180.0F));

  // A running scene notices another range.
  SceneUses changed;
  profile.motion = {540, 180};
  TEST_ASSERT_TRUE(show->patch.set(1, profile, show->patch.address(1)) == PatchResult::Ok);
  changed.resolve(*show, scene);
  TEST_ASSERT_FALSE(uses == changed);
}

static void test_player_limits_flashes() {
  const Scene scene = movingScene(1.0F);
  Player player;
  player.start(scene);
  player.advance(500, 100.0F, 1.0F);  // limited to 1 Hz: half a cycle
  TEST_ASSERT_EQUAL_UINT16(65535, player.state(0).get(Capability::Green));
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
    Player player;
    BeatTime time;
    time.bpm = 120.0F;
    player.start(scene, time);
    for (const uint16_t pan : expected) {
      player.advance(0, 1.0F, kFlashHz, time);
      TEST_ASSERT_UINT16_WITHIN(2, pan, player.state(0).get(Capability::Pan));
      time.position += BeatTime::kBeat;
    }
  }
}

static Scene wavingScene(DimmerShape shape, float cyclesPerSecond) {
  Scene scene = staticScene(kFullValue);
  scene.dimmerCount = 1;
  scene.dimmers[0].shape = shape;
  scene.dimmers[0].cyclesPerSecond = cyclesPerSecond;
  scene.targets[0].dimmer = 0;
  return scene;
}

static uint16_t dimmerOf(const Player& player, size_t fixture = 0) {
  return player.state(fixture).get(Capability::Dimmer);
}

static void test_dimmer_validation() {
  Scene scene = wavingScene(DimmerShape::Sine, 1.0F);
  TEST_ASSERT_TRUE(scene.isValid());
  scene.targets[0].dimmer = 1;
  TEST_ASSERT_FALSE(scene.isValid());
  scene.targets[0].dimmer = -2;
  TEST_ASSERT_FALSE(scene.isValid());
  scene = wavingScene(DimmerShape::Sine, NAN);
  TEST_ASSERT_FALSE(scene.isValid());
  scene = wavingScene(DimmerShape::Sine, 1.0F);
  scene.dimmerCount = kMaxSceneEffects + 1;
  TEST_ASSERT_FALSE(scene.isValid());
}

static void test_wave_scales_the_base_dimmer() {
  Scene scene = wavingScene(DimmerShape::RampDown, 1.0F);
  scene.targetCount = 2;
  scene.targets[1] = scene.targets[0];
  scene.targets[1].id = 2;
  scene.targets[1].dimmerOffset = 0x80000000U;
  scene.targets[0].base.set(Capability::Dimmer, 30000);
  Player player;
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
  Player player;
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
  Player player;
  BeatTime time;
  time.bpm = beats ? 240.0F : 0.0F;
  player.start(scene, time);
  player.share();
  int flashes = 0;
  bool wasBright = true;
  for (int ms = 0; ms < 20000; ms += 5) {
    time.position += static_cast<uint64_t>(static_cast<double>(time.bpm) / 60000.0 * 5.0 *
                                           static_cast<double>(BeatTime::kBeat));
    player.advance(5, 100.0F, limit, time);
    const float light = static_cast<float>(player.state(0).get(Capability::Dimmer)) / 65535.0F *
                        static_cast<float>(player.state(0).get(Capability::Red)) / 65535.0F;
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
      scene.targets[0].base.set(Capability::Red, kFullValue);
      scene.dimmers[0].beatsPerCycle = beats ? 1 : 0;
      if (colors) {
        scene.gradientCount = 1;
        scene.gradients[0].colors = {Rgb{65535, 0, 0}, Rgb{0, 0, 0}};
        scene.gradients[0].colorCount = 2;
        scene.gradients[0].cyclesPerSecond = 4.0F;
        scene.gradients[0].beatsPerColor = beats ? 1 : 0;
        scene.targets[0].gradient = 0;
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
  scene.targets[0].gradient = 0;
  Player player;
  player.start(scene);
  player.share();
  player.advance(250, 1.0F, 2.0F);  // at 1 Hz
  TEST_ASSERT_UINT16_WITHIN(1, 49151, dimmerOf(player));
  scene.gradients[0].colorCount = 1;  // never changes
  player.start(scene);
  player.share();
  player.advance(250, 1.0F, 2.0F);  // at 2 Hz
  TEST_ASSERT_UINT16_WITHIN(1, 32768, dimmerOf(player));
}

// Which of the fixtures 0 to 3 are lit, for example "X--X".
static std::string litFixtures(const Player& player) {
  std::string text;
  for (size_t i = 0; i < 4; ++i) text += dimmerOf(player, i) > 32768 ? 'X' : '-';
  return text;
}

static Scene chasingScene() {
  Scene scene = wavingScene(DimmerShape::Chase, 1.0F);
  scene.targetCount = 4;
  for (uint8_t i = 0; i < 4; ++i) {
    scene.targets[i] = scene.targets[0];
    scene.targets[i].id = i + 1U;
    scene.targets[i].dimmerOffset = i * 0x30000000U;  // has no effect
  }
  return scene;
}

static void test_chase_follows_the_targets() {
  Scene scene = chasingScene();
  Player player;
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);  // the middle of the first step
  for (const char* expected : {"X---", "-X--", "--X-", "---X", "X---"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
  scene.targets[2].dimmer = SceneTarget::kNone;  // fixture 2 is always on
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  for (const char* expected : {"X-X-", "-XX-", "--XX", "X-X-"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
  scene = chasingScene();
  std::swap(scene.targets[0], scene.targets[3]);
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  for (const char* expected : {"---X", "-X--", "--X-", "X---"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
}

static void test_chase_steps_on_beats() {
  Scene scene = chasingScene();
  scene.dimmers[0].beatsPerCycle = 2;
  for (const float direction : {1.0F, -1.0F}) {
    scene.dimmers[0].cyclesPerSecond = direction;
    Player player;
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
        scene.targetCount = fixtures;
        for (SceneTarget& target : scene.targets) target.base.set(Capability::Red, kFullValue);
        scene.dimmers[0].pattern = static_cast<ChasePattern>(pattern);
        scene.dimmers[0].cyclesPerSecond = 5.0F;
        scene.dimmers[0].beatsPerCycle = beats ? 1 : 0;
        TEST_ASSERT_LESS_OR_EQUAL_INT(41, flashesIn20Seconds(scene, beats, 2.0F));
      }
    }
  }
}

// --- Groups ---

static SceneTarget groupTarget(uint32_t id) {
  SceneTarget target;
  target.isGroup = true;
  target.id = id;
  target.base.set(Capability::Dimmer, kFullValue);
  return target;
}

// For example "0:2 3:0": the fixtures in their order, each with its target.
static std::string castText(const Scene& scene) {
  const SceneCast cast = castOf(*show, scene);
  std::string text;
  for (size_t i = 0; i < cast.count; ++i) {
    if (i > 0) text += ' ';
    text += std::to_string(cast.members[i].fixture) + ':' + std::to_string(cast.members[i].target);
  }
  return text;
}

static void test_targets_decide_about_their_fixtures() {
  Scene scene;
  controlAll(scene);
  scene.targetCount = 3;
  scene.targets[0] = groupTarget(addGroup({3, 0, 1}));
  scene.targets[1] = groupTarget(addGroup({1, 2}));  // fixture 1 belongs to the first group
  scene.targets[2].id = 1;                           // fixture 0 on its own
  TEST_ASSERT_EQUAL_STRING("3:0 1:0 2:1 0:2", castText(scene).c_str());
  std::swap(scene.targets[0], scene.targets[1]);
  TEST_ASSERT_EQUAL_STRING("1:0 2:0 3:1 0:2", castText(scene).c_str());
  scene.targets[1].id = 99;  // unknown
  scene.targets[2].id = 99;
  TEST_ASSERT_EQUAL_STRING("1:0 2:0", castText(scene).c_str());
  show->groups[1].fixtureCount = 0;  // empty
  TEST_ASSERT_EQUAL_STRING("", castText(scene).c_str());
  show->patch.remove(3);
  scene.targets[1].id = 101;
  TEST_ASSERT_EQUAL_STRING("0:1 1:1", castText(scene).c_str());
}

static void test_group_sets_every_fixture() {
  while (show->patch.size() < kMaxFixtures) addFixture(makeHead());
  Scene scene;
  controlAll(scene);
  scene.targetCount = 1;
  scene.targets[0] = groupTarget(addGroup({}));
  for (size_t i = 0; i < kMaxFixtures; ++i) show->groups[0].add(i);
  Player player;
  player.start(scene);
  for (size_t i = 0; i < kMaxFixtures; ++i) TEST_ASSERT_EQUAL_UINT16(65535, dimmerOf(player, i));
}

static void test_chase_follows_the_group_without_gaps() {
  FixtureProfile gobo;  // has no brightness
  gobo.footprint = 1;
  gobo.mappingCount = 1;
  gobo.mappings[0] = {Capability::Gobo, 0};
  addFixture(gobo);
  Scene scene = wavingScene(DimmerShape::Chase, 1.0F);
  scene.targets[0] = groupTarget(addGroup({2, 4, 0, 3}));
  scene.targets[0].dimmer = 0;
  Player player;
  player.start(scene);
  player.advance(500, 1.0F, kFlashHz);
  for (const char* expected : {"--X-", "X---", "---X", "--X-"}) {
    TEST_ASSERT_EQUAL_STRING(expected, litFixtures(player).c_str());
    player.advance(1000, 1.0F, kFlashHz);
  }
}

static void test_spread_shifts_the_fixtures_of_a_group() {
  Scene scene = movingScene(0.0F);
  scene.targets[0] = groupTarget(addGroup({3, 2, 1, 0}));
  scene.targets[0].movement = scene.targets[0].gradient = 0;
  scene.movements[0].spread = Spread::Row;
  scene.gradients[0].spread = Spread::Alternate;
  scene.targets[0].movementOffset = 0x10000000U;
  SceneUses uses;
  uses.resolve(*show, scene);
  TEST_ASSERT_EQUAL_HEX32(0x10000000U, uses.fixtures[3].movementOffset);
  TEST_ASSERT_EQUAL_HEX32(0xD0000000U, uses.fixtures[2].movementOffset);
  TEST_ASSERT_EQUAL_HEX32(0x90000000U, uses.fixtures[1].movementOffset);
  TEST_ASSERT_EQUAL_HEX32(0x50000000U, uses.fixtures[0].movementOffset);
  TEST_ASSERT_EQUAL_HEX32(0U, uses.fixtures[1].gradientOffset);
  TEST_ASSERT_EQUAL_HEX32(0x80000000U, uses.fixtures[0].gradientOffset);
  scene.control(ScenePart::Movement, false);
  uses.resolve(*show, scene);
  TEST_ASSERT_EQUAL_INT8(SceneTarget::kNone, uses.fixtures[0].movement);
  TEST_ASSERT_EQUAL_INT8(0, uses.fixtures[0].gradient);
}

static void test_parts_of_capabilities_and_fixtures() {
  TEST_ASSERT_TRUE(partOf(Capability::Gobo) == ScenePart::Beam);
  TEST_ASSERT_TRUE(partOf(Capability::ColorWheel) == ScenePart::Color);
  TEST_ASSERT_TRUE(partOf(Capability::Uv) == ScenePart::Color);
  TEST_ASSERT_TRUE(partOf(Capability::Shutter) == ScenePart::Brightness);
  TEST_ASSERT_TRUE(partOf(Capability::Tilt) == ScenePart::Movement);
  TEST_ASSERT_TRUE(partOf(Capability::Zoom) == ScenePart::Beam);
  TEST_ASSERT_TRUE(partOf(Capability::PrismRotation) == ScenePart::Beam);
  TEST_ASSERT_TRUE(partOf(Capability::ColorTemperature) == ScenePart::Color);
  FixtureProfile profile;
  profile.footprint = 1;
  profile.mappingCount = 1;
  profile.mappings[0] = {Capability::Red, 0};
  TEST_ASSERT_TRUE(suits(profile.capabilities(), ScenePart::Color));
  TEST_ASSERT_TRUE(suits(profile.capabilities(), ScenePart::Brightness));  // dims the red
  TEST_ASSERT_FALSE(suits(profile.capabilities(), ScenePart::Movement));
  profile.mappings[0].capability = Capability::Shutter;
  TEST_ASSERT_FALSE(suits(profile.capabilities(), ScenePart::Color));
  TEST_ASSERT_TRUE(suits(profile.capabilities(), ScenePart::Brightness));
  TEST_ASSERT_FALSE(suits(profile.capabilities(), ScenePart::Beam));
  profile.mappings[0].capability = Capability::Zoom;
  TEST_ASSERT_TRUE(suits(profile.capabilities(), ScenePart::Beam));
  TEST_ASSERT_FALSE(suits(profile.capabilities(), ScenePart::Color));
}

static void test_player_only_sets_its_part() {
  Player player;
  player.start(movingScene(0.0F));
  FixtureState state;
  state.set(Capability::Pan, 7).set(Capability::Dimmer, 8);
  player.render(0, ScenePart::Color, state);
  TEST_ASSERT_EQUAL_UINT16(65535, state.get(Capability::Red));
  TEST_ASSERT_EQUAL_UINT16(7, state.get(Capability::Pan));
  TEST_ASSERT_EQUAL_UINT16(8, state.get(Capability::Dimmer));
}

// Each effect decides on its own whether it follows the tempo of the music.
static void test_tempo_only_affects_effects_that_follow_it() {
  Scene scene = movingScene(0.5F);
  scene.movements[0].followsTempo = false;
  SceneUses uses;
  uses.resolve(*show, scene);
  ScenePlayer player;
  player.start({1, 1}, scene, uses);
  player.advance(1000, {0.5F, 2.0F}, kFlashHz);
  FixtureState state;
  player.render(0, ScenePart::Color, state);
  player.render(0, ScenePart::Movement, state);
  TEST_ASSERT_EQUAL_UINT16(65535, state.get(Capability::Green));      // half a cycle
  // A quarter: 90 + 27 degrees.
  TEST_ASSERT_UINT16_WITHIN(1, 61166, state.get(Capability::Tilt));
}

// Two bars with three sections each, after the four heads.
static void test_effects_for_sections_or_whole_fixtures() {
  FixtureProfile bar;
  bar.footprint = 6;
  bar.sectionCount = 3;
  for (uint8_t i = 0; i < 3; ++i) {
    bar.mappings[bar.mappingCount++] = {Capability::Red, i, ChannelMapping::kNoFine, i};
    bar.mappings[bar.mappingCount++] = {Capability::Pan, static_cast<uint16_t>(3 + i),
                                        ChannelMapping::kNoFine, i};
  }
  for (const uint32_t address : {100U, 200U}) {
    TEST_ASSERT_TRUE(show->patch.add(bar, *DmxAddress::fromNumber(address)) == PatchResult::Ok);
  }
  for (size_t i = 4; i < 10; ++i) show->fixtures[i].id = static_cast<uint32_t>(i + 1);
  Scene scene;
  controlAll(scene);
  scene.targetCount = 1;
  // The order does not have to follow the sections.
  scene.targets[0] = SceneTarget();
  scene.targets[0].isGroup = true;
  scene.targets[0].id = addGroup({0, 4, 5, 7, 8, 9, 6});
  scene.targets[0].gradient = scene.targets[0].movement = scene.targets[0].dimmer = 0;
  scene.gradientCount = scene.movementCount = scene.dimmerCount = 1;
  scene.gradients[0].colorCount = 1;
  scene.dimmers[0].shape = DimmerShape::Chase;
  scene.gradients[0].spread = scene.movements[0].spread = Spread::Row;

  SceneUses uses;
  const auto check = [&](uint8_t count, std::initializer_list<uint8_t> positions) {
    uses.resolve(*show, scene);
    TEST_ASSERT_EQUAL_UINT8(count, uses.chaseLengths[0]);
    size_t i = 0;
    for (const size_t fixture : {0U, 4U, 5U, 7U, 8U, 9U, 6U}) {
      const uint8_t position = *(positions.begin() + i++);
      const uint32_t offset = spreadOffset(Spread::Row, position, count);
      TEST_ASSERT_EQUAL_UINT8(position, uses.fixtures[fixture].chasePosition);
      TEST_ASSERT_EQUAL_HEX32(offset, uses.fixtures[fixture].gradientOffset);
      TEST_ASSERT_EQUAL_HEX32(offset, uses.fixtures[fixture].movementOffset);
    }
  };
  check(7, {0, 1, 2, 3, 4, 5, 6});
  scene.gradients[0].wholeFixtures = scene.movements[0].wholeFixtures = true;
  scene.dimmers[0].wholeFixtures = true;
  check(3, {0, 1, 1, 2, 2, 2, 1});
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_scene_validation);
  RUN_TEST(test_player_combines_base_values_and_effects);
  RUN_TEST(test_player_applies_speed_and_offsets);
  RUN_TEST(test_player_uses_the_range_of_each_head);
  RUN_TEST(test_player_limits_flashes);
  RUN_TEST(test_points_are_reached_on_beats);
  RUN_TEST(test_dimmer_validation);
  RUN_TEST(test_wave_scales_the_base_dimmer);
  RUN_TEST(test_wave_follows_beats);
  RUN_TEST(test_flash_limit_covers_color_and_brightness_together);
  RUN_TEST(test_color_and_brightness_share_the_flash_limit);
  RUN_TEST(test_chase_follows_the_targets);
  RUN_TEST(test_chase_steps_on_beats);
  RUN_TEST(test_flash_limit_covers_chases);
  RUN_TEST(test_targets_decide_about_their_fixtures);
  RUN_TEST(test_group_sets_every_fixture);
  RUN_TEST(test_chase_follows_the_group_without_gaps);
  RUN_TEST(test_spread_shifts_the_fixtures_of_a_group);
  RUN_TEST(test_parts_of_capabilities_and_fixtures);
  RUN_TEST(test_player_only_sets_its_part);
  RUN_TEST(test_tempo_only_affects_effects_that_follow_it);
  RUN_TEST(test_effects_for_sections_or_whole_fixtures);
  return UNITY_END();
}

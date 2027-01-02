// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "uniglow/controller.h"
#include "uniglow/show_json.h"

using namespace uniglow;

// Keeps documents in memory and can fail on request.
class MemoryStorage : public Storage {
 public:
  using Key = std::pair<StorageKind, uint32_t>;

  bool write(StorageKey key, std::string_view content) override {
    if (writesUntilFailure == 0) return false;
    --writesUntilFailure;
    documents[{key.kind, key.id}] = content;
    return true;
  }
  bool remove(StorageKey key) override {
    if (writesUntilFailure == 0) return false;
    documents.erase({key.kind, key.id});
    return true;
  }
  ReadResult read(StorageKey key, char* buffer, size_t capacity, size_t& size) override {
    if (failReads) return ReadResult::Failed;
    const auto found = documents.find({key.kind, key.id});
    if (found == documents.end()) return ReadResult::Missing;
    if (found->second.size() > capacity) return ReadResult::TooLarge;
    size = found->second.copy(buffer, capacity);
    return ReadResult::Ok;
  }
  bool list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) override {
    count = 0;
    if (failReads) return false;
    for (const auto& [key, content] : documents) {
      if (key.first != kind) continue;
      if (count == capacity) return false;
      ids[count++] = key.second;
    }
    return true;
  }
  bool quarantine(StorageKey key) override {
    broken.push_back(documents[{key.kind, key.id}]);
    documents.erase({key.kind, key.id});
    return true;
  }

  std::string& scene(uint32_t id) { return documents[{StorageKind::Scene, id}]; }
  std::string& fixture(uint32_t id) { return documents[{StorageKind::Fixture, id}]; }
  std::string& group(uint32_t id) { return documents[{StorageKind::Group, id}]; }
  std::string& live() { return documents[{StorageKind::Live, 0}]; }

  std::map<Key, std::string> documents;
  std::vector<std::string> broken;
  int writesUntilFailure = 1000000;
  bool failReads = false;
};

static MemoryStorage storage;
static std::unique_ptr<Controller> controller;

static void restart() {
  controller = std::make_unique<Controller>();
  TEST_ASSERT_TRUE(controller->open(storage));
}

void setUp() {
  storage = MemoryStorage();
  restart();
}
void tearDown() {}

static std::string sceneJson(const Show& show, size_t index) {
  std::string buffer(kMaxJsonBytes, '\0');
  JsonWriter json(buffer.data(), buffer.size());
  writeScene(json, show.sceneInfo[index], show.scenes[index]);
  TEST_ASSERT_TRUE(json.ok());
  return std::string(json.text());
}

static std::string show() {
  std::string all;
  for (size_t i = 0; i < controller->show().sceneCount; ++i) {
    all += sceneJson(controller->show(), i);
  }
  return all;
}

static FixtureDraft dimmerAt(uint32_t address, const char* name = "Dimmer") {
  FixtureDraft draft;
  draft.name.set(name);
  draft.address = *DmxAddress::fromNumber(address);
  draft.profile.footprint = 1;
  draft.profile.mappingCount = 1;
  draft.profile.mappings[0] = {Capability::Dimmer, 0};
  return draft;
}

static uint32_t addFixture(uint32_t address) {
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, dimmerAt(address)) == EditResult::Ok);
  return id;
}

static EditResult saveSwitch(uint32_t& id, uint32_t revision, const char* name, SwitchMode mode,
                             std::initializer_list<SwitchChannel> channels) {
  ShowSwitch draft;
  draft.name.set(name);
  draft.mode = mode;
  for (const SwitchChannel& channel : channels) TEST_ASSERT_TRUE(draft.add(channel));
  return controller->saveSwitch(id, revision, draft);
}

static uint32_t addSwitch(const char* name, std::initializer_list<SwitchChannel> channels = {},
                          SwitchMode mode = SwitchMode::Toggle) {
  uint32_t id = 0;
  TEST_ASSERT_TRUE(saveSwitch(id, 0, name, mode, channels) == EditResult::Ok);
  return id;
}

// A device without functions, for example a fog machine.
static FixtureDraft plainAt(uint32_t address, uint16_t footprint = 1) {
  FixtureDraft draft;
  draft.name.set("Fog machine");
  draft.address = *DmxAddress::fromNumber(address);
  draft.profile.footprint = footprint;
  return draft;
}

static uint32_t addPlain(uint32_t address, uint16_t footprint = 1) {
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, plainAt(address, footprint)) == EditResult::Ok);
  return id;
}

static uint32_t layer(size_t fixture, ScenePart part) {
  return controller->live().layers.get(fixture, part);
}

// --- Format ---

static void test_first_start_saves_the_sample_show() {
  TEST_ASSERT_EQUAL_size_t(4 + 2 + 24 + 2 + 1, storage.documents.size());
  const std::string first = sceneJson(controller->show(), 0);
  restart();
  TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  TEST_ASSERT_EQUAL_size_t(24, controller->show().sceneCount);
  TEST_ASSERT_EQUAL_size_t(2, controller->show().groupCount);
  TEST_ASSERT_EQUAL_STRING(first.c_str(), sceneJson(controller->show(), 0).c_str());
  TEST_ASSERT_TRUE(storage.broken.empty());
}

// All fixtures, all effects and only values that need many characters.
static void test_largest_scene_fits_and_survives_a_round_trip() {
  FixtureDraft draft = dimmerAt(1);
  for (const uint32_t id : {1U, 2U, 3U, 4U}) controller->deleteFixture(id);
  for (uint32_t i = 0; i < kMaxFixtures; ++i) addFixture(i + 1);
  uint32_t id = 0;
  draft.address = *DmxAddress::fromNumber(100);
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Full);

  auto scene = std::make_unique<Scene>();
  scene->name.set(std::string(Name::kMaxBytes, '"'));
  scene->parts.fill(true);
  scene->fadeMs = 59999;
  scene->fadeBeats = 64;
  scene->gradientCount = scene->movementCount = scene->dimmerCount = kMaxSceneEffects;
  for (size_t i = 0; i < kMaxSceneEffects; ++i) {
    scene->gradients[i].colorCount = kMaxGradientColors;
    scene->gradients[i].cyclesPerSecond = -0.12345678F;
    scene->gradients[i].beatsPerColor = 64;
    scene->movements[i] = {{-123.45F, 123.45F}, 12.345F, 23.456F, -0.12345678F, 256};
    scene->movements[i].shape = MovementShape::Points;
    scene->movements[i].rotation = 0x1F9ADD37U;
    scene->movements[i].seed = 54321;
    scene->movements[i].hold = 23456;
    scene->movements[i].pointCount = kMaxMovementPoints;
    scene->movements[i].points.fill({12345, 54321});
    scene->dimmers[i] = {DimmerShape::RampDown, 12345, 54321, -0.12345678F, 256, 23456, 34567,
                         ChasePattern::Alternate, kMaxFixtures};
    scene->gradients[i].spread = Spread::Alternate;
    scene->movements[i].spread = Spread::Alternate;
    scene->dimmers[i].spread = Spread::Center;
    scene->gradients[i].followsTempo = false;
    scene->movements[i].followsTempo = false;
    scene->dimmers[i].followsTempo = false;
    scene->gradients[i].wholeFixtures = true;
    scene->movements[i].wholeFixtures = true;
    scene->dimmers[i].wholeFixtures = true;
  }
  scene->targetCount = kMaxFixtures;
  for (uint8_t i = 0; i < kMaxFixtures; ++i) {
    SceneTarget& target = scene->targets[i];
    target.id = controller->show().fixtures[i].id;
    target.gradient = target.movement = target.dimmer = 7;
    target.gradientOffset = target.movementOffset = 0x1F9ADD37U;
    target.dimmerOffset = 0x1F9ADD37U;
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      if (SceneTarget::isOptional(capability)) continue;
      const int value = isDiscrete(capability) ? 200 : 8091 + 137 * i;
      target.base.set(capability, static_cast<uint16_t>(value));
    }
    target.base.set(Capability::Shutter, 0);
  }
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, *scene) == EditResult::Ok);
  const std::string before = sceneJson(controller->show(), 24);
  TEST_ASSERT_LESS_THAN_size_t(kMaxSceneBytes, before.size());
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_STRING(before.c_str(), sceneJson(controller->show(), 24).c_str());
  const Movement& movement = controller->show().scenes[24].movements[7];
  TEST_ASSERT_TRUE(movement.shape == MovementShape::Points);
  TEST_ASSERT_EQUAL_UINT16(54321, movement.seed);
  TEST_ASSERT_EQUAL_UINT16(23456, movement.hold);
  TEST_ASSERT_EQUAL_UINT8(kMaxMovementPoints, movement.pointCount);
  TEST_ASSERT_EQUAL_UINT16(54321, movement.points[7].tilt);
  const DimmerEffect& dimmer = controller->show().scenes[24].dimmers[7];
  TEST_ASSERT_TRUE(dimmer.shape == DimmerShape::RampDown);
  TEST_ASSERT_TRUE(dimmer.pattern == ChasePattern::Alternate);
  TEST_ASSERT_EQUAL_UINT16(12345, dimmer.low);
  TEST_ASSERT_EQUAL_UINT16(54321, dimmer.high);
  TEST_ASSERT_EQUAL_UINT16(23456, dimmer.hold);
  TEST_ASSERT_EQUAL_UINT16(34567, dimmer.fade);
  TEST_ASSERT_EQUAL_UINT8(kMaxFixtures, dimmer.width);
  TEST_ASSERT_EQUAL_UINT16(256, dimmer.beatsPerCycle);
  TEST_ASSERT_TRUE(dimmer.spread == Spread::Center);
  TEST_ASSERT_FALSE(dimmer.followsTempo);
  TEST_ASSERT_TRUE(dimmer.wholeFixtures);
  TEST_ASSERT_EQUAL_INT8(7, controller->show().scenes[24].targets[63].dimmer);
  TEST_ASSERT_EQUAL_UINT16(8091 + 137 * 63,
                           controller->show().scenes[24].targets[63].base.get(Capability::Tilt));
}

static void test_every_16_bit_value_survives() {
  const Show& show = controller->show();
  auto scene = std::make_unique<Scene>(show.scenes[0]);
  scene->targetCount = 4;
  for (uint32_t i = 0; i < 4; ++i) {
    scene->targets[i] = SceneTarget();
    scene->targets[i].id = i + 1;
  }
  JsonDocument document;
  JsonProblem problem;
  std::string buffer(kMaxJsonBytes, '\0');
  for (uint32_t value = 0; value <= 65535; value += 4) {
    for (size_t i = 0; i < 4; ++i) {
      const auto shifted = static_cast<uint16_t>(value + i);
      scene->targets[i].base.set(Capability::Pan, shifted);
    }
    JsonWriter json(buffer.data(), buffer.size());
    writeScene(json, show.sceneInfo[0], *scene);
    TEST_ASSERT_TRUE(document.parse(json.text()) == JsonError::None);
    TEST_ASSERT_TRUE(readScene(document.root(), show, false, *scene, problem));
    for (size_t i = 0; i < 4; ++i) {
      TEST_ASSERT_EQUAL_UINT16(value + i, scene->targets[i].base.get(Capability::Pan));
    }
  }
}

static bool readsFixture(const std::string& text) {
  JsonDocument document;
  FixtureDraft draft;
  JsonProblem problem;
  return document.parse(text) == JsonError::None && readFixture(document.root(), draft, problem);
}

static std::string replaced(std::string text, const std::string& from, const std::string& to) {
  const size_t position = text.find(from);
  TEST_ASSERT_TRUE_MESSAGE(position != std::string::npos, from.c_str());
  return text.replace(position, from.size(), to);
}

static void test_rejects_invalid_fixtures() {
  const std::string good = storage.fixture(3);
  TEST_ASSERT_TRUE(readsFixture(good));
  const std::pair<const char*, const char*> changes[] = {
      {"\"name\":\"Head 1\"", "\"name\":\"\""},
      {"\"name\":\"Head 1\"", "\"name\":\"a\\nb\""},
      {"\"name\":\"Head 1\"", "\"name\":7"},
      {"\"address\":11", "\"address\":0"},
      {"\"address\":11", "\"address\":513"},
      {"\"address\":11", "\"address\":1.5"},
      {"\"address\":11", "\"other\":11"},
      {"\"footprint\":13", "\"footprint\":0"},
      {"\"footprint\":13", "\"footprint\":12"},
      {"\"footprint\":13", "\"footprint\":513"},
      {"\"shutterOpen\":255", "\"shutterOpen\":256"},
      {"\"dimmerOff\":0", "\"dimmerOff\":-1"},
      {"\"dimmerLow\":0", "\"dimmerLow\":1.5"},
      {"\"dimmerLow\":0", "\"dimmerLow\":null"},
      {"\"dimmerHigh\":255", "\"dimmerHigh\":256"},
      {"\"panRange\":540", "\"panRange\":9"},
      {"\"panRange\":540", "\"panRange\":1081"},
      {"\"panRange\":540", "\"panRange\":180.5"},
      {"\"tiltRange\":270", "\"tiltRange\":0"},
      {"\"tiltRange\":270", "\"tiltRange\":null"},
      {"\"type\":\"pan\"", "\"type\":\"tilt\""},
      {"\"type\":\"pan\"", "\"type\":\"strobe\""},
      {"\"channel\":1,", "\"channel\":0,"},
      {"\"channel\":1,", "\"channel\":3,"},
      {"\"fine\":2", "\"fine\":1"},
      {"\"channels\":[", "\"channels\":[1,"},
  };
  for (const auto& [from, to] : changes) {
    TEST_ASSERT_FALSE_MESSAGE(readsFixture(replaced(good, from, to)), to);
  }
}

static void test_motion_range_survives_a_restart() {
  const std::string old = replaced(storage.fixture(3), ",\"panRange\":540,\"tiltRange\":270", "");
  storage.fixture(3) = old;  // from version 9
  restart();
  const Show& show = controller->show();
  const size_t head = show.findFixture(3);
  TEST_ASSERT_TRUE(show.patch.profile(head).motion == (MotionRange{540, 270}));

  FixtureDraft draft;
  draft.name = show.fixtures[head].name;
  draft.address = show.patch.address(head);
  draft.profile = show.patch.profile(head);
  draft.profile.motion = {1080, 180};
  uint32_t id = 3;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, draft) == EditResult::Ok);
  restart();
  TEST_ASSERT_TRUE(controller->show().patch.profile(head).motion == (MotionRange{1080, 180}));
  draft.profile.motion.tilt = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 2, draft) == EditResult::Invalid);
}

static void test_filters_survive_a_restart() {
  FixtureDraft draft = dimmerAt(508);
  draft.profile.footprint = 5;
  draft.profile.mappings[1] = {Capability::Red, 1, 2, 0, true};
  draft.profile.mappings[2] = {Capability::Green, 3, -1, 0, true};
  draft.profile.mappings[3] = {Capability::Blue, 4, -1, 0, true};
  draft.profile.mappingCount = 4;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  const std::string good = storage.fixture(id);
  TEST_ASSERT_TRUE(good.find(R"({"type":"cyan","channel":2,"fine":3},{"type":"magenta","channel":4},)"
                             R"({"type":"yellow","channel":5})") != std::string::npos);
  restart();
  const Show& show = controller->show();
  const FixtureProfile& profile = show.patch.profile(show.findFixture(id));
  for (size_t i = 1; i < 4; ++i) {
    TEST_ASSERT_TRUE(profile.mappings[i].isFilter);
    TEST_ASSERT_TRUE(profile.mappings[i].capability == draft.profile.mappings[i].capability);
  }
  TEST_ASSERT_FALSE(profile.mappings[0].isFilter);
  TEST_ASSERT_FALSE(readsFixture(replaced(good, "\"magenta\"", "\"green\"")));
  TEST_ASSERT_FALSE(readsFixture(replaced(good, "\"magenta\"", "\"cyan\"")));
}

static void test_beam_survives_a_restart() {
  FixtureDraft draft = dimmerAt(508);
  draft.profile.footprint = 5;
  draft.profile.mappings[1] = {Capability::Zoom, 1, 2};
  draft.profile.mappings[2] = {Capability::GoboRotation, 3};
  draft.profile.mappings[3] = {Capability::Prism, 4};
  draft.profile.mappingCount = 4;
  draft.profile.beam[Capability::Zoom] = {200, 10, 0, 12345};
  draft.profile.beam[Capability::GoboRotation] = {130, 189, 191};
  draft.profile.beam[Capability::Prism] = {0, 128};
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  const std::string good = storage.fixture(id);
  const std::string beam = R"("beam":{"zoom":{"low":200,"high":10,"rest":0.18837},)"
                           R"("goboRotation":{"low":130,"high":189,"stop":191},)"
                           R"("prism":{"low":0,"high":128}},)";
  TEST_ASSERT_TRUE(good.find(beam) != std::string::npos);
  restart();
  const auto profile = [&] {
    const Show& show = controller->show();
    return show.patch.profile(show.findFixture(id));
  };
  TEST_ASSERT_EQUAL_UINT8(200, profile().beam[Capability::Zoom].low);
  TEST_ASSERT_EQUAL_UINT8(10, profile().beam[Capability::Zoom].high);
  TEST_ASSERT_EQUAL_UINT16(12345, profile().beam[Capability::Zoom].rest);
  TEST_ASSERT_EQUAL_UINT8(191, profile().beam[Capability::GoboRotation].stop);
  TEST_ASSERT_EQUAL_UINT8(128, profile().beam[Capability::Prism].high);

  // Without values, the usual ones apply.
  TEST_ASSERT_TRUE(readsFixture(replaced(good, beam, "")));
  TEST_ASSERT_TRUE(readsFixture(replaced(good, beam, "\"beam\":{},")));
  const std::pair<const char*, const char*> broken[] = {
      {"\"beam\":{\"zoom\":{\"low\":200,\"high\":10,\"rest\":0.18837},", "\"beam\":[],\"x\":{"},
      {"\"low\":200", "\"low\":256"},
      {"\"low\":200", "\"low\":-1"},
      {"\"low\":200,", ""},
      {"\"low\":200,", "\"low\":200,\"more\":1,"},
      {"\"rest\":0.18837", "\"rest\":1.1"},
      {",\"rest\":0.18837", ""},
      {",\"rest\":0.18837", ",\"rest\":0.5,\"stop\":0"},
      {",\"stop\":191", ""},
      {",\"stop\":191", ",\"stop\":\"191\""},
      {"\"high\":128", "\"high\":128,\"rest\":0"},
      {"\"prism\":{\"low\"", "\"frost\":{\"low\""},  // the fixture has none
      {"\"prism\":{\"low\"", "\"dimmer\":{\"low\""},
      {"\"prism\":{\"low\":0,\"high\":128}", "\"prism\":null"},
  };
  for (const auto& [from, to] : broken) {
    TEST_ASSERT_TRUE_MESSAGE(good.find(from) != std::string::npos, from);
    TEST_ASSERT_FALSE_MESSAGE(readsFixture(replaced(good, from, to)), to);
  }
}

static void test_usual_beam_values() {
  FixtureDraft draft = dimmerAt(511);
  draft.profile.footprint = 2;
  draft.profile.mappings[1] = {Capability::Iris, 1};
  draft.profile.mappingCount = 2;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  storage.fixture(id) =
      replaced(storage.fixture(id), R"("beam":{"iris":{"low":255,"high":0}},)", "");
  restart();
  const Show& show = controller->show();
  const BeamRange& iris = show.patch.profile(show.findFixture(id)).beam[Capability::Iris];
  TEST_ASSERT_EQUAL_UINT8(255, iris.low);
  TEST_ASSERT_EQUAL_UINT8(0, iris.high);
}

static void test_dimmer_range_survives_a_restart() {
  FixtureDraft draft = dimmerAt(512);
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  storage.fixture(id) = replaced(storage.fixture(id),
                                 ",\"dimmerOff\":0,\"dimmerLow\":0,\"dimmerHigh\":255", "");
  restart();  // with a fixture from version 11
  const auto range = [&] {
    const Show& show = controller->show();
    return show.patch.profile(show.findFixture(id)).dimmer;
  };
  TEST_ASSERT_TRUE(range().isFull());

  draft.profile.dimmer = {1, 134, 8};
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, draft) == EditResult::Ok);
  restart();
  TEST_ASSERT_TRUE(range() == (DimmerRange{1, 134, 8}));
  // Only dimmers with 8 bits can have it.
  const std::string good = storage.fixture(id);
  TEST_ASSERT_FALSE(readsFixture(replaced(replaced(good, "\"footprint\":1", "\"footprint\":2"),
                                          "\"channel\":1", "\"channel\":1,\"fine\":2")));
}

static void test_fixed_channels_survive_a_restart() {
  FixtureDraft draft = dimmerAt(511);
  draft.profile.footprint = 2;
  draft.profile.fixedCount = 1;
  draft.profile.fixedChannels[0] = {1, 200};
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  const std::string good = storage.fixture(id);
  const char* const fixed = R"({"type":"fixed","channel":2,"value":200})";
  TEST_ASSERT_TRUE(good.find(fixed) != std::string::npos);
  restart();
  const Show& show = controller->show();
  const FixtureProfile& profile = show.patch.profile(show.findFixture(id));
  TEST_ASSERT_EQUAL_UINT8(1, profile.mappingCount);
  TEST_ASSERT_EQUAL_UINT8(1, profile.fixedCount);
  TEST_ASSERT_EQUAL_UINT16(1, profile.fixedChannels[0].offset);
  TEST_ASSERT_EQUAL_UINT8(200, profile.fixedChannels[0].value);
  TEST_ASSERT_EQUAL_UINT8(200, controller->renderFrame(0).get(511));

  TEST_ASSERT_TRUE(readsFixture(replaced(good, "\"value\":200", "\"value\":0")));
  TEST_ASSERT_TRUE(readsFixture(replaced(good, "\"value\":200", "\"value\":255")));
  for (const char* broken : {
           R"({"type":"fixed","channel":2})",
           R"({"type":"fixed","channel":2,"value":256})",
           R"({"type":"fixed","channel":2,"value":-1})",
           R"({"type":"fixed","channel":2,"value":1.5})",
           R"({"type":"fixed","channel":2,"value":"1"})",
           R"({"type":"fixed","channel":2,"value":null})",
           R"({"type":"fixed","channel":2,"value":1,"fine":1})",
           R"({"type":"fixed","channel":0,"value":1})",
           R"({"type":"fixed","channel":1,"value":1})",  // used by the dimmer
           R"({"type":"fixed","channel":3,"value":1})",
           R"({"type":"fixed.fine","channel":2,"value":1})",
           R"({"type":"red","channel":2,"value":1})",
       }) {
    TEST_ASSERT_FALSE_MESSAGE(readsFixture(replaced(good, fixed, broken)), broken);
  }
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsFixture(good.substr(0, length)));
  }
}

// All functions and fixed channels, with numbers that need many characters.
static void test_largest_fixture_fits() {
  for (const uint32_t id : {1U, 2U, 3U, 4U}) controller->deleteFixture(id);
  FixtureDraft draft;
  draft.name.set(std::string(Name::kMaxBytes, '"'));
  FixtureProfile& profile = draft.profile;
  profile.footprint = 512;
  profile.sectionCount = kMaxSections;
  for (SectionInfo& section : draft.sections) section.name = draft.name;
  // Eight functions for each section, with 16 bits if possible. In half of the
  // sections, they are those of the beam.
  for (uint16_t i = 0; i < kMaxFixtureChannels; ++i) {
    const size_t first = i / 8 % 2 == 0 ? 1 : static_cast<size_t>(Capability::Zoom);
    const auto capability = static_cast<Capability>(first + i % 8);
    const bool hasFine = first == 1 || i % 8 < 2;
    profile.mappings[profile.mappingCount++] = {
        capability, static_cast<uint16_t>(100 + i),
        hasFine ? static_cast<int16_t>(250 + i) : ChannelMapping::kNoFine,
        static_cast<uint8_t>(i / 8)};
  }
  for (uint16_t i = 0; i < kMaxFixedChannels; ++i) {
    profile.fixedChannels[profile.fixedCount++] = {static_cast<uint16_t>(400 + i), 255};
  }
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  // See test/storage/nvs_storage.cpp.
  TEST_ASSERT_LESS_THAN_size_t(12000, storage.fixture(id).size());
  std::string tooMany = storage.fixture(id);
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_UINT8(kMaxFixedChannels, controller->show().patch.profile(0).fixedCount);
  tooMany.insert(tooMany.rfind(']'), R"(,{"type":"fixed","channel":500,"value":1})");
  TEST_ASSERT_FALSE(readsFixture(tooMany));
}

// Red sections with a shared dimmer.
static FixtureDraft barAt(uint32_t address, uint8_t sections) {
  FixtureDraft draft = dimmerAt(address, "Bar");
  FixtureProfile& profile = draft.profile;
  profile.sectionCount = sections;
  if (sections > 1) profile.mappings[0].section = ChannelMapping::kShared;
  for (uint8_t i = 0; i < sections; ++i) {
    profile.mappings[profile.mappingCount++] = {Capability::Red, profile.footprint++,
                                                ChannelMapping::kNoFine, i};
  }
  return draft;
}

static std::string membersOf(size_t group) {
  std::string text;
  const FixtureGroup& members = controller->show().groups[group];
  for (size_t i = 0; i < members.fixtureCount; ++i) {
    text += std::to_string(controller->show().fixtures[members.fixtures[i]].id) + " ";
  }
  return text;
}

static void test_sections_survive_a_restart() {
  FixtureDraft draft = barAt(500, 3);
  draft.sections[1].name.set("Ring");
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(25, id);
  uint32_t next = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(next, 0, dimmerAt(490)) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(28, next);  // each section has an id
  const std::string good = storage.fixture(25);
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  const Show& show = controller->show();
  for (const uint32_t section : {25U, 26U, 27U}) {
    const size_t index = show.findFixture(section);
    TEST_ASSERT_TRUE(index != Show::kNotFound);
    TEST_ASSERT_EQUAL_UINT8(3, show.patch.profile(index).sectionCount);
    TEST_ASSERT_EQUAL_STRING("Bar", show.fixtures[index].name.c_str());
    TEST_ASSERT_EQUAL_STRING(section == 26 ? "Ring" : "",
                             show.fixtures[index].section.c_str());
  }
  TEST_ASSERT_TRUE(readsFixture(good));
  const std::pair<const char*, const char*> changes[] = {
      {",\"section\":3", ",\"section\":4"},
      {",\"section\":3", ",\"section\":0"},
      {",\"section\":3", ",\"section\":null"},
      {",\"section\":3", ""},              // only a dimmer or shutter can be shared
      {",\"section\":3", ",\"section\":2"},  // twice red
      {"\"name\":\"Ring\"", "\"name\":7"},
      {"\"name\":\"Ring\"", "\"name\":\" \""},
      {"\"name\":\"Ring\"", "\"title\":\"Ring\""},
      {"{\"id\":26,\"name\":\"Ring\"},", ""},
      {"\"id\":26", "\"id\":-1"},
      {"\"sections\":[", "\"sections\":[1,"},
      {"\"sections\":[", "\"sections\":{},\"x\":["},
      {"\"sections\":[", "\"x\":["},
  };
  for (const auto& [from, to] : changes) {
    TEST_ASSERT_FALSE_MESSAGE(readsFixture(replaced(good, from, to)), to);
  }
  std::string many = R"({"name":""})";
  for (size_t i = 0; i < kMaxSections; ++i) many += R"(,{"name":""})";
  TEST_ASSERT_FALSE(readsFixture(replaced(good, "\"sections\":[", "\"sections\":[" + many + ",")));
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsFixture(good.substr(0, length)));
  }

  // Wrong ids in the storage: missing, twice, of another fixture, not the own one.
  for (const char* wrong : {"", "\"id\":25,", "\"id\":1,", "\"id\":0,"}) {
    storage.fixture(25) = replaced(good, "\"id\":26,", wrong);
    storage.broken.clear();
    restart();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, storage.broken.size(), wrong);
    TEST_ASSERT_TRUE(controller->show().findFixture(27) == Show::kNotFound);
  }
}

static void test_number_of_sections_can_change() {
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, barAt(100, 2)) == EditResult::Ok);  // 25, 26
  uint32_t groupId = 1;
  FixtureGroup group = controller->show().groups[0];
  const Show& show = controller->show();
  group.fixtureCount = 0;
  for (const uint32_t member : {1U, 25U, 26U, 2U}) group.add(show.findFixture(member));
  TEST_ASSERT_TRUE(controller->saveGroup(groupId, 1, group) == EditResult::Ok);
  controller->startScene(1);

  // New ones join the group behind the others and the running scenes.
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, barAt(100, 4)) == EditResult::Ok);
  TEST_ASSERT_EQUAL_STRING("1 25 26 27 28 2 ", membersOf(0).c_str());
  TEST_ASSERT_EQUAL_UINT32(1, layer(show.findFixture(28), ScenePart::Color));
  restart();
  TEST_ASSERT_EQUAL_STRING("1 25 26 27 28 2 ", membersOf(0).c_str());

  // Only the first section stands for the whole fixture.
  uint32_t section = 26;
  TEST_ASSERT_TRUE(controller->saveFixture(section, 2, barAt(100, 4)) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->deleteFixture(section) == EditResult::NotFound);

  // Removed ones leave groups and scenes.
  auto scene = std::make_unique<Scene>(show.scenes[0]);
  scene->targets[0].isGroup = scene->targets[1].isGroup = false;
  scene->targets[0].id = 26;
  scene->targets[1].id = 28;
  scene->targets[2] = scene->targets[1];
  scene->targets[2].id = 27;
  scene->targetCount = 3;
  uint32_t sceneId = 1;
  TEST_ASSERT_TRUE(controller->saveScene(sceneId, 1, *scene) == EditResult::Ok);
  storage.writesUntilFailure = 2;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 2, barAt(100, 2)) == EditResult::StorageFailed);
  TEST_ASSERT_EQUAL_UINT8(3, controller->show().scenes[0].targetCount);
  TEST_ASSERT_EQUAL_STRING("1 25 26 27 28 2 ", membersOf(0).c_str());
  storage.writesUntilFailure = 1000;
  controller->saveLiveState(0, true);
  TEST_ASSERT_TRUE(controller->saveFixture(id, 2, barAt(100, 2)) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->saveLiveState(100000));
  for (int i = 0; i < 2; ++i) {
    TEST_ASSERT_EQUAL_STRING("1 25 26 2 ", membersOf(0).c_str());
    TEST_ASSERT_EQUAL_UINT8(1, controller->show().scenes[0].targetCount);
    TEST_ASSERT_EQUAL_UINT32(3, controller->show().sceneInfo[0].revision);
    restart();
  }
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_TRUE(controller->deleteFixture(id) == EditResult::Ok);
  TEST_ASSERT_EQUAL_STRING("1 2 ", membersOf(0).c_str());
  TEST_ASSERT_EQUAL_UINT8(0, controller->show().scenes[0].targetCount);
  TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  // The ids are not used again.
  TEST_ASSERT_EQUAL_UINT32(29, addFixture(100));
}

// Scene 1 of the sample show with everything in it, for tests that break it.
static const char* const kScene =
    R"({"id":1,"revision":1,"name":"All","parts":["color","brightness","movement","beam"],)"
    R"("fadeMs":2000,"fadeBeats":4,"automation":{"enabled":true,"energy":["calm","strong"]},)"
    R"("gradients":[{"colors":["#ff1800","#ff8400"],)"
    R"("cyclesPerSecond":0.1,"beatsPerColor":4,"followsTempo":true,"spread":"alternate"}],)"
    R"("movements":[{"shape":"circle","center":[-12.5,45],"size":[15.25,10],"rotation":0,)"
    R"("seed":0,"hold":0,"points":[],"cyclesPerSecond":0.2,"beatsPerCycle":16,)"
    R"("followsTempo":false,"spread":"row"}],"dimmers":[{"shape":"chase","low":0,"high":1,)"
    R"("hold":0.50001,"fade":0.25,"pattern":"bounce","width":2,"cyclesPerSecond":1.5,)"
    R"("beatsPerCycle":3,"followsTempo":true,"spread":"same"}],"beams":[],"targets":[{"group":1,)"
    R"("base":{"dimmer":1},"gradient":0,"gradientOffset":0,"movement":null,"movementOffset":0,)"
    R"("dimmer":0,"dimmerOffset":0.5},{"fixture":4,"base":{"dimmer":1,"gobo":7},"gradient":0,)"
    R"("gradientOffset":0,"movement":0,"movementOffset":0.5,"dimmer":null,"dimmerOffset":0}]})";

static bool readsScene(const std::string& text, Scene& scene, bool skipUnknown = false,
                       std::string* code = nullptr) {
  static JsonDocument document;
  JsonProblem problem;
  const bool ok = document.parse(text) == JsonError::None &&
                  readScene(document.root(), controller->show(), skipUnknown, scene, problem);
  if (code) *code = problem.code;
  return ok;
}

static void test_rejects_invalid_scenes() {
  const std::string good = kScene;
  static Scene scene;
  const auto reads = [&](const std::string& text, bool skipUnknown = false) {
    return readsScene(text, scene, skipUnknown);
  };
  TEST_ASSERT_TRUE(reads(good));
  std::string buffer(kMaxJsonBytes, '\0');
  JsonWriter json(buffer.data(), buffer.size());
  writeScene(json, {1, 1}, scene);
  TEST_ASSERT_EQUAL_STRING(good.c_str(), std::string(json.text()).c_str());
  TEST_ASSERT_EQUAL_HEX32(0x80000000U, scene.targets[0].dimmerOffset);
  TEST_ASSERT_TRUE(scene.targets[0].isGroup);
  TEST_ASSERT_FALSE(scene.targets[1].isGroup);
  TEST_ASSERT_TRUE(scene.movements[0].spread == Spread::Row);
  TEST_ASSERT_FALSE(scene.movements[0].followsTempo);

  const auto nine = [&](const std::string& list) {
    const size_t start = good.find("\"" + list + "\":[{") + list.size() + 4;
    const std::string one = good.substr(start, good.find("}]", start) + 1 - start);
    std::string text = one;
    for (int i = 0; i < 8; ++i) text += "," + one;
    return replaced(good, one, text);
  };
  for (const char* list : {"gradients", "movements", "dimmers"}) {
    TEST_ASSERT_FALSE_MESSAGE(reads(nine(list)), list);
  }
  const std::pair<const char*, const char*> changes[] = {
      {"\"parts\":[\"color\",\"brightness\",\"movement\",\"beam\"]", "\"parts\":[]"},
      {"\"parts\":[\"color\",", "\"parts\":[\"color\",\"color\","},
      {"\"parts\":[\"color\",", "\"parts\":[\"sound\","},
      {"\"parts\":[\"color\",", "\"parts\":[0,"},
      {"\"parts\":[\"color\",\"brightness\",\"movement\",\"beam\"]", "\"parts\":null"},
      {"\"parts\":[\"color\",\"brightness\",\"movement\",\"beam\"]", "\"parts\":\"color\""},
      {"\"parts\":[\"color\",\"brightness\",\"movement\",\"beam\"],", ""},
      {"\"fadeMs\":2000", "\"fadeMs\":2000,\"followsTempo\":true"},
      {"\"fadeMs\":2000", "\"fadeMs\":2000,\"fixtures\":[]"},
      {"\"fadeBeats\":4,", ""},
      {"\"enabled\":true", "\"enabled\":1"},
      {"\"enabled\":true,", ""},
      {"\"calm\",\"strong\"", ""},
      {"\"calm\",\"strong\"", "\"calm\",\"calm\""},
      {"\"calm\",\"strong\"", "\"wild\""},
      {"\"calm\",\"strong\"", "0"},
      {"[\"calm\",\"strong\"]", "\"calm\""},
      {"[\"calm\",\"strong\"]", "null"},
      {"\"energy\":", "\"x\":1,\"energy\":"},
      {"\"energy\":", "\"minBpm\":90,\"energy\":"},
      {"\"automation\":{", "\"automation\":1,\"x\":{"},
      {",\"beatsPerColor\":4", ""},
      {",\"followsTempo\":true", ""},
      {",\"spread\":\"", ",\"unknown\":\""},
      {"\"seed\":0,", ""},
      {"\"fadeMs\":2000", "\"fadeMs\":60001"},
      {"\"fadeMs\":2000", "\"fadeMs\":-1"},
      {"\"fadeBeats\":4", "\"fadeBeats\":65"},
      {"\"beatsPerColor\":4", "\"beatsPerColor\":65"},
      {"\"beatsPerColor\":4", "\"beatsPerColor\":0.5"},
      {"\"beatsPerCycle\":16", "\"beatsPerCycle\":257"},
      {"\"beatsPerCycle\":16", "\"beatsPerCycle\":null"},
      {"\"shape\":\"circle\"", "\"shape\":\"spiral\""},
      {"\"shape\":\"circle\"", "\"shape\":\"a name that is far too long\""},
      {"\"shape\":\"circle\"", "\"shape\":null"},
      {"\"shape\":\"circle\"", "\"shape\":\"points\""},
      {"\"rotation\":0", "\"rotation\":1.1"},
      {"\"seed\":0", "\"seed\":65536"},
      {"\"seed\":0,\"hold\":0", "\"seed\":0,\"hold\":0.91"},
      {"\"points\":[]", "\"points\":{}"},
      {"\"points\":[]", "\"points\":[[0.5]]"},
      {"\"points\":[]", "\"points\":[[0,0,0]]"},
      {"\"points\":[]", "\"points\":[[0,1.1]]"},
      {"\"points\":[]", "\"points\":[[0,0],[0,0],[0,0],[0,0],[0,0],[0,0],[0,0],[0,0],[0,0]]"},
      {"\"followsTempo\":true", "\"followsTempo\":1"},
      {"\"spread\":\"alternate\"", "\"spread\":\"wild\""},
      {"\"spread\":\"row\"", "\"spread\":1"},
      {"\"spread\":\"row\"", "\"spread\":\"row\",\"wholeFixtures\":1"},
      {"\"spread\":\"same\"", "\"spread\":\"\""},
      {"\"colors\":[\"#ff1800\",\"#ff8400\"]", "\"colors\":[]"},
      {"\"#ff1800\"", "\"ff1800\""},
      {"\"#ff1800\"", "\"#ff180g\""},
      {"\"#ff1800\"", "\"#ff18000\""},
      {"\"#ff1800\"", "\"#000000\",\"#000000\",\"#000000\",\"#000000\""},
      {"\"cyclesPerSecond\":0.1", "\"cyclesPerSecond\":5.1"},
      {"\"center\":[", "\"center\":[0.5,"},
      {"\"center\":[-12.5,45]", "\"center\":[-180.1,45]"},
      {"\"center\":[-12.5,45]", "\"center\":[180.1,45]"},
      {"\"center\":[-12.5,45]", "\"center\":[0,-0.1]"},
      {"\"center\":[-12.5,45]", "\"center\":[0,135.1]"},
      {"\"center\":[-12.5,45]", "\"center\":[0,null]"},
      {"\"center\":[-12.5,45],", ""},
      {"\"size\":[15.25,10]", "\"size\":[60.1,10]"},
      {"\"size\":[15.25,10]", "\"size\":[15,-0.1]"},
      {"\"size\":[15.25,10]", "\"size\":[15]"},
      {"\"size\":[15.25,10]", "\"size\":15"},
      {"\"size\":[15.25,10],", ""},
      {"\"size\":[15.25,10]", "\"radius\":[0.1,0.1]"},
      {"\"size\":", "\"radius\":[0.1,0.1],\"size\":"},
      {"\"dimmer\":1", "\"dimmer\":1.1"},
      {"\"dimmer\":1", "\"gobo\":0.5"},
      {"\"dimmer\":1", "\"shutter\":2"},
      {"\"dimmer\":1", "\"laser\":1"},
      {"\"gradient\":0", "\"gradient\":1"},
      {"\"gradient\":0", "\"gradient\":-1"},
      {"\"gradientOffset\":0", "\"gradientOffset\":1.5"},
      {"\"shape\":\"chase\"", "\"shape\":\"strobe\""},
      {"\"shape\":\"chase\"", "\"shape\":5"},
      {"\"shape\":\"chase\",", ""},
      {"\"pattern\":\"bounce\"", "\"pattern\":\"a name that is far too long\""},
      {"\"low\":0,\"high\":1", "\"low\":-0.1,\"high\":1"},
      {"\"low\":0,\"high\":1", "\"low\":0,\"high\":1.1"},
      {"\"hold\":0.50001", "\"hold\":0.91"},
      {"\"fade\":0.25", "\"fade\":null"},
      {"\"width\":2", "\"width\":0"},
      {"\"width\":2", "\"width\":65"},
      {"\"cyclesPerSecond\":1.5", "\"cyclesPerSecond\":-5.1"},
      {"\"beatsPerCycle\":3", "\"beatsPerCycle\":257"},
      {"\"beatsPerCycle\":3", "\"beatsPerCycle\":3,\"more\":1"},
      {"\"dimmers\":[{", "\"dimmers\":[1,{"},
      {"\"dimmer\":0,", "\"dimmer\":1,"},
      {"\"dimmerOffset\":0.5", "\"dimmerOffset\":1.5"},
      {"\"targets\":[", "\"targets\":[1,"},
      {"\"targets\":[", "\"targets\":{},\"x\":["},
      {"\"group\":1,", ""},
      {"\"group\":1", "\"group\":\"1\""},
      {"\"group\":1", "\"group\":99"},
      {"\"group\":1", "\"id\":1"},
      {"\"group\":1", "\"group\":1,\"id\":1"},
      {"\"group\":1", "\"group\":1,\"fixture\":1"},
      {"\"group\":1", "\"fixture\":4"},
      {"\"fixture\":4", "\"fixture\":99"},
      {"\"fixture\":4", "\"group\":1"},
  };
  for (const auto& [from, to] : changes) {
    TEST_ASSERT_FALSE_MESSAGE(reads(replaced(good, from, to)), to);
  }
  // Scenes from version 6 are only used by hand.
  TEST_ASSERT_TRUE(reads(replaced(
      good, "\"automation\":{\"enabled\":true,\"energy\":[\"calm\",\"strong\"]},", "")));
  TEST_ASSERT_FALSE(scene.automation.enabled);
  // Those from versions 7 and 8 fit all music.
  TEST_ASSERT_TRUE(reads(replaced(good, "\"energy\":[\"calm\",\"strong\"]",
                                  "\"minBpm\":90,\"maxBpm\":110")));
  TEST_ASSERT_TRUE(scene.automation.enabled);
  TEST_ASSERT_TRUE((EnergySet{true, true, true}) == scene.automation.energy);
  std::string code;
  readsScene(replaced(good, "\"group\":1", "\"group\":99"), scene, false, &code);
  TEST_ASSERT_EQUAL_STRING("unknown_group", code.c_str());
  readsScene(replaced(good, "\"fixture\":4", "\"fixture\":99"), scene, false, &code);
  TEST_ASSERT_EQUAL_STRING("unknown_fixture", code.c_str());
  TEST_ASSERT_TRUE(reads(replaced(good, "\"group\":1", "\"group\":99"), true));
  TEST_ASSERT_EQUAL_UINT8(1, scene.targetCount);
  TEST_ASSERT_TRUE(reads(replaced(good, "\"fixture\":4", "\"fixture\":99"), true));
  TEST_ASSERT_TRUE(scene.targets[0].isGroup);
  // More targets than there can be fixtures.
  std::string many;
  for (int i = 0; i < 65; ++i) many += "{\"fixture\":4,\"base\":{}},";
  TEST_ASSERT_FALSE(reads(replaced(good, "\"targets\":[", "\"targets\":[" + many), true));
}

static void test_truncated_scenes_are_rejected() {
  static Scene scene;
  const std::string good = kScene;
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsScene(good.substr(0, length), scene, true));
  }
}

static void test_beam_of_a_scene_survives() {
  static Scene scene;
  scene = Scene();
  scene.name.set("Stars");
  scene.control(ScenePart::Beam);
  scene.targetCount = 2;
  scene.targets[0].id = 3;
  scene.targets[0]
      .choose(Capability::Zoom, 0)
      .choose(Capability::Iris, kFullValue)  // the same as the default, but chosen
      .choose(Capability::Gobo, 0)
      .choose(Capability::Prism, 1);
  scene.targets[1].id = 4;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, scene) == EditResult::Ok);
  const std::string& text = storage.documents[{StorageKind::Scene, id}];
  TEST_ASSERT_TRUE(text.find(R"("parts":["beam"])") != std::string::npos);
  TEST_ASSERT_TRUE(text.find(R"("base":{"gobo":0,"zoom":0,"iris":1,"prism":1})") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(text.find(R"("base":{})") != std::string::npos);
  restart();
  const Show& show = controller->show();
  const Scene& loaded = show.scenes[show.findScene(id)];
  for (const Capability chosen :
       {Capability::Zoom, Capability::Iris, Capability::Gobo, Capability::Prism}) {
    TEST_ASSERT_TRUE(loaded.targets[0].chosen.has(chosen));
  }
  TEST_ASSERT_FALSE(loaded.targets[0].chosen.has(Capability::Focus));
  TEST_ASSERT_TRUE(loaded.targets[1].chosen.isEmpty());
  TEST_ASSERT_TRUE(readsScene(text, scene));
  TEST_ASSERT_FALSE(readsScene(replaced(text, "\"prism\":1", "\"prism\":2"), scene));
  TEST_ASSERT_FALSE(readsScene(replaced(text, "\"zoom\":0", "\"zoom\":1.5"), scene));
}

static void test_beam_effects_survive_a_restart() {
  static Scene scene;
  const std::string focus =
      R"({"function":"focus","shape":"rampUp","low":0.2,"high":0.8,"cyclesPerSecond":0.1,)"
      R"("beatsPerCycle":8,"followsTempo":true,"spread":"row"})";
  const std::string gobo =
      R"({"function":"gobo","gobos":["Stars",7,"Stars"],"order":"random","seed":65535,)"
      R"("cyclesPerSecond":-0.5,"beatsPerCycle":0,"followsTempo":false,"spread":"same",)"
      R"("wholeFixtures":true})";
  const std::string prism =
      R"({"function":"prism","cyclesPerSecond":0.1,"beatsPerCycle":256,"followsTempo":true,)"
      R"("spread":"alternate"})";
  const auto with = [](const std::string& beams) {
    return replaced(kScene, "\"beams\":[]", "\"beams\":" + beams);
  };
  const std::string good = with("[" + focus + "," + gobo + "," + prism + "]");
  TEST_ASSERT_TRUE(readsScene(good, scene));
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, scene) == EditResult::Ok);
  const std::string text = storage.documents[{StorageKind::Scene, id}];
  for (const std::string& effect : {focus, gobo, prism}) {
    TEST_ASSERT_TRUE_MESSAGE(text.find(effect) != std::string::npos, text.c_str());
  }
  restart();
  const Show& show = controller->show();
  const size_t index = show.findScene(id);
  TEST_ASSERT_EQUAL_UINT8(3, show.scenes[index].beamCount);
  TEST_ASSERT_TRUE(text == sceneJson(show, index));
  TEST_ASSERT_EQUAL_UINT8(1, show.scenes[index].goboCount);
  // Scenes from version 16 have none. What was read before does not stay.
  TEST_ASSERT_TRUE(readsScene(replaced(kScene, "\"beams\":[],", ""), scene));
  TEST_ASSERT_EQUAL_UINT8(0, scene.beamCount);

  for (const std::string& beams :
       {std::string("{}"), std::string("null"), std::string("[7]"), std::string("[{}]"),
        "[" + focus + "," + focus + "]"}) {
    TEST_ASSERT_FALSE_MESSAGE(readsScene(with(beams), scene), beams.c_str());
  }
  const std::pair<std::string, std::string> broken[] = {
      {"\"focus\"", "\"dimmer\""},
      {"\"focus\"", "\"colorTemperature\""},
      {"\"focus\"", "\"prism\""},
      {"\"focus\"", "\"gobo\""},
      {"\"focus\"", "7"},
      {"\"rampUp\"", "\"pulse\""},
      {"\"rampUp\"", "\"chase\""},
      {"\"low\":0.2", "\"low\":1.1"},
      {"\"low\":0.2", "\"low\":-0.1"},
      {"\"high\":0.8,", ""},
      {"\"high\":0.8", "\"high\":0.8,\"seed\":1"},
      {"\"beatsPerCycle\":8", "\"beatsPerCycle\":257"},
      {"\"cyclesPerSecond\":-0.5", "\"cyclesPerSecond\":-5.1"},
      {"\"gobo\"", "\"zoom\""},
      {"[\"Stars\",7,\"Stars\"]", "[\"Stars\"]"},
      {"[\"Stars\",7,\"Stars\"]", "[1,2,3,4,5,6,7,8,9]"},
      {"[\"Stars\",7,\"Stars\"]", "\"Stars\""},
      {"[\"Stars\",7,", "[\"Stars\",256,"},
      {"[\"Stars\",7,", "[\"Stars\",null,"},
      {"[\"Stars\",7,", "[\"Stars\",\"\","},
      {"[\"Stars\",7,", "[\"Stars\",\"1234567890123456789012345\","},
      {"\"random\"", "\"center\""},
      {"\"seed\":65535", "\"seed\":65536"},
      {"\"beatsPerCycle\":256", "\"beatsPerCycle\":256,\"low\":0"},
  };
  for (const auto& [from, to] : broken) {
    TEST_ASSERT_FALSE_MESSAGE(readsScene(replaced(good, from, to), scene), to.c_str());
  }
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsScene(good.substr(0, length), scene));
  }
}

// With all effects, and with fixed values for everything in all targets.
static void test_largest_scene_for_the_beam_fits() {
  for (const uint32_t id : {1U, 2U, 3U, 4U}) controller->deleteFixture(id);
  for (uint32_t i = 0; i < kMaxFixtures; ++i) addFixture(i + 1);
  auto scene = std::make_unique<Scene>();
  scene->name.set(std::string(Name::kMaxBytes, '"'));
  scene->control(ScenePart::Beam);
  scene->beamCount = kMaxBeamEffects;
  constexpr Capability kBeams[] = {Capability::Gobo, Capability::Prism, Capability::Zoom,
                                   Capability::Focus, Capability::Iris, Capability::Frost,
                                   Capability::GoboRotation, Capability::PrismRotation};
  for (size_t i = 0; i < kMaxBeamEffects; ++i) {
    BeamEffect& beam = scene->beams[i];
    beam.capability = kBeams[i];
    beam.shape = DimmerShape::RampDown;
    beam.low = 12345;
    beam.high = 54321;
    beam.order = GoboOrder::Random;
    beam.seed = 54321;
    beam.cyclesPerSecond = -0.12345678F;
    beam.beatsPerCycle = 256;
    beam.followsTempo = false;
    beam.spread = Spread::Alternate;
    beam.wholeFixtures = true;
  }
  for (size_t i = 0; i < kMaxGoboSteps; ++i) {
    Name name;
    name.set(std::string(kMaxGoboNameBytes - 1, '"') + std::to_string(i));
    TEST_ASSERT_TRUE(scene->addGobo(scene->beams[0], name));
  }
  scene->targetCount = kMaxFixtures;
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    SceneTarget& target = scene->targets[i];
    target.id = controller->show().fixtures[i].id;
    target.base.set(Capability::Dimmer, kFullValue);
    for (const Capability capability : kBeams) target.choose(capability, 12345);
    target.choose(Capability::Prism, 1).choose(Capability::Gobo, 0);
    target.gobo = static_cast<int8_t>(i % kMaxGoboSteps);
  }
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, *scene) == EditResult::Ok);
  const size_t index = controller->show().findScene(id);
  const std::string before = sceneJson(controller->show(), index);
  TEST_ASSERT_LESS_THAN_size_t(kMaxSceneBytes, before.size());
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_STRING(before.c_str(), sceneJson(controller->show(), index).c_str());
}

static void setGobos(FixtureProfile& profile,
                     std::initializer_list<std::pair<const char*, uint8_t>> gobos) {
  profile.goboCount = 0;
  for (const auto& [name, value] : gobos) {
    Gobo& gobo = profile.gobos[profile.goboCount++];
    TEST_ASSERT_TRUE(gobo.name.set(name));
    gobo.value = value;
  }
}

static void test_gobo_names_survive_a_restart() {
  FixtureDraft draft = dimmerAt(508);
  draft.profile.footprint = 2;
  draft.profile.mappings[1] = {Capability::Gobo, 1};
  draft.profile.mappingCount = 2;
  setGobos(draft.profile, {{"Stars", 255}, {"Blätter \"1\"", 0}});
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, draft) == EditResult::Ok);
  const std::string good = storage.fixture(id);
  const std::string gobos =
      R"("gobos":[{"name":"Stars","value":255},{"name":"Blätter \"1\"","value":0}],)";
  TEST_ASSERT_TRUE(good.find(gobos) != std::string::npos);
  restart();
  const FixtureProfile& profile =
      controller->show().patch.profile(controller->show().findFixture(id));
  TEST_ASSERT_EQUAL_UINT8(2, profile.goboCount);
  TEST_ASSERT_EQUAL_UINT8(255, profile.findGobo("Stars")->value);
  TEST_ASSERT_EQUAL_UINT8(0, profile.findGobo("Blätter \"1\"")->value);
  TEST_ASSERT_NULL(profile.findGobo("stars"));

  TEST_ASSERT_TRUE(readsFixture(replaced(good, gobos, "")));
  TEST_ASSERT_TRUE(readsFixture(replaced(good, gobos, "\"gobos\":[],")));
  const std::string longest(kMaxGoboNameBytes, 'a');
  TEST_ASSERT_TRUE(readsFixture(replaced(good, "Stars", longest)));
  const std::pair<std::string, std::string> broken[] = {
      {gobos, "\"gobos\":{},"},
      {gobos, "\"gobos\":null,"},
      {gobos, "\"gobos\":[7],"},
      {"\"value\":255", "\"value\":256"},
      {"\"value\":255", "\"value\":-1"},
      {"\"value\":255", "\"value\":1.5"},
      {",\"value\":255", ""},
      {",\"value\":255", ",\"value\":255,\"more\":1"},
      {"\"Stars\"", "7"},
      {"\"Stars\"", "\"\""},
      {"\"Stars\"", "\" \""},
      {"\"Stars\"", "\"" + longest + "a\""},
      {"\"Stars\"", R"("Blätter \"1\"")"},       // twice
      {"\"type\":\"gobo\"", "\"type\":\"red\""},  // no channel for it
  };
  for (const auto& [from, to] : broken) {
    TEST_ASSERT_FALSE_MESSAGE(readsFixture(replaced(good, from, to)), to.c_str());
  }
  std::string many;
  for (size_t i = 0; i <= kMaxGobos; ++i) {
    many += R"({"name":"G)" + std::to_string(i) + R"(","value":1},)";
  }
  TEST_ASSERT_FALSE(readsFixture(
      replaced(good, gobos, "\"gobos\":[" + many.substr(0, many.size() - 1) + "],")));
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsFixture(good.substr(0, length)));
  }
}

static void test_scenes_refer_to_gobos_by_name() {
  static Scene scene;
  scene = Scene();
  scene.name.set("Gobos");
  scene.control(ScenePart::Beam);
  scene.targetCount = 2;
  scene.targets[0].id = 3;
  scene.targets[1].id = 4;
  Name name;
  name.set("Rings");
  TEST_ASSERT_TRUE(scene.chooseGobo(scene.targets[0], name));
  TEST_ASSERT_TRUE(scene.chooseGobo(scene.targets[1], name));
  TEST_ASSERT_EQUAL_UINT8(1, scene.goboCount);
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, scene) == EditResult::Ok);
  const std::string text = storage.documents[{StorageKind::Scene, id}];
  TEST_ASSERT_TRUE(text.find(R"({"fixture":3,"base":{"gobo":"Rings"},)") != std::string::npos);
  restart();
  const Show& show = controller->show();
  const Scene& loaded = show.scenes[show.findScene(id)];
  TEST_ASSERT_EQUAL_UINT8(1, loaded.goboCount);
  TEST_ASSERT_EQUAL_STRING("Rings", loaded.gobos[0].c_str());
  TEST_ASSERT_EQUAL_INT8(0, loaded.targets[1].gobo);
  TEST_ASSERT_TRUE(loaded.targets[1].chosen.has(Capability::Gobo));
  // Names and numbers can be mixed. What was read before does not stay.
  const std::string first = R"("fixture":3,"base":{"gobo":"Rings"})";
  TEST_ASSERT_TRUE(readsScene(replaced(text, first, R"("fixture":3,"base":{"gobo":9})"), scene));
  TEST_ASSERT_EQUAL_UINT8(1, scene.goboCount);
  TEST_ASSERT_EQUAL_INT8(SceneTarget::kNone, scene.targets[0].gobo);
  TEST_ASSERT_EQUAL_UINT16(9, scene.targets[0].base.get(Capability::Gobo));
  for (const char* bad : {"\"\"", "\" \"", "\"1234567890123456789012345\"", "[]", "null", "256"}) {
    const std::string to = std::string(R"("fixture":3,"base":{"gobo":)") + bad + "}";
    TEST_ASSERT_FALSE_MESSAGE(readsScene(replaced(text, first, to), scene), bad);
  }
  TEST_ASSERT_FALSE(
      readsScene(replaced(text, first, R"("fixture":3,"base":{"prism":"Rings"})"), scene));
  TEST_ASSERT_TRUE(readsScene(text, scene));
  scene.targets[0].gobo = static_cast<int8_t>(scene.goboCount);
  TEST_ASSERT_FALSE(scene.isValid());

  scene = Scene();
  for (size_t i = 0; i <= kMaxSceneGobos; ++i) {
    name.set("G" + std::to_string(i));
    TEST_ASSERT_TRUE(scene.chooseGobo(scene.targets[0], name) == (i < kMaxSceneGobos));
  }
}

// The flash must have space for all scenes.
static void test_too_large_scenes_are_rejected() {
  static Scene scene;
  scene = Scene();
  scene.name.set("Huge");
  scene.control(ScenePart::Beam);
  scene.targetCount = kMaxSceneTargets;
  for (size_t i = 0; i < kMaxSceneTargets; ++i) {
    scene.targets[i].id = static_cast<uint32_t>(i + 1);
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      scene.targets[i].base.set(capability, isDiscrete(capability) ? 200 : 12345);
    }
    scene.targets[i].choose(Capability::ColorTemperature, 12345);
  }
  const size_t count = controller->show().sceneCount;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveScene(id, 0, scene) == EditResult::TooLarge);
  TEST_ASSERT_EQUAL_size_t(count, controller->show().sceneCount);
}

static void test_rejects_invalid_settings() {
  const std::string good = storage.documents[{StorageKind::Settings, 0}];
  const auto reads = [](const std::string& text) {
    JsonDocument document;
    EngineConfig config;
    JsonProblem problem;
    return document.parse(text) == JsonError::None && readSettings(document.root(), config, problem);
  };
  TEST_ASSERT_TRUE(reads(good));
  const std::pair<const char*, const char*> changes[] = {
      {"\"maxFlashHz\":3", "\"maxFlashHz\":3.1"}, {"\"maxFlashHz\":3", "\"maxFlashHz\":0"},
      {"\"smoothingMs\":1000", "\"smoothingMs\":0"}, {"\"minFactor\":0.5", "\"minFactor\":2"},
      {"\"tempoSpeed\":{", "\"tempoSpeed\":{\"x\":1,"},
      {"\"minLookMs\":90000", "\"minLookMs\":9999"},
      {"\"minLookMs\":90000", "\"minLookMs\":300001"},
      {"\"maxLookMs\":300000", "\"maxLookMs\":3600001"},
      {"\"variationMs\":60000", "\"variationMs\":1"},
      {"\"variationMs\":60000", "\"variationMs\":60000,\"x\":1"},
      {"\"variationMs\":60000", "\"y\":0"},
      {"\"minSoundChange\":0.5", "\"minSoundChange\":1.1"},
      {"\"minSoundChange\":0.5", "\"minSoundChange\":-0.1"},
      {"\"minSoundChange\":0.5", "\"minSoundChange\":null"},
      {"\"followEnergy\":true", "\"followEnergy\":1"}};
  for (const auto& [from, to] : changes) {
    TEST_ASSERT_FALSE_MESSAGE(reads(replaced(good, from, to)), to);
  }
  TEST_ASSERT_TRUE(reads(replaced(good, "\"variationMs\":60000", "\"variationMs\":0")));
  TEST_ASSERT_TRUE(reads(replaced(good, "\"minSoundChange\":0.5", "\"minSoundChange\":0")));
  // As in version 8.
  TEST_ASSERT_TRUE(reads(replaced(good, ",\"followEnergy\":true", "")));
  // As in version 7.
  TEST_ASSERT_TRUE(reads(replaced(good, ",\"minSoundChange\":0.5", "")));
  // As in version 6.
  const size_t automation = good.find(",\"automation\":");
  TEST_ASSERT_TRUE(automation != std::string::npos);
  TEST_ASSERT_TRUE(reads(good.substr(0, automation) + "}"));
}

// --- Editing ---

static void test_fixture_edits() {
  uint32_t id = addFixture(512);
  TEST_ASSERT_EQUAL_UINT32(25, id);
  TEST_ASSERT_TRUE(controller->saveFixture(id, 7, dimmerAt(1)) == EditResult::Conflict);
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, dimmerAt(1)) == EditResult::Overlap);
  FixtureDraft wide = dimmerAt(512);
  wide.profile.footprint = 2;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, wide) == EditResult::OutOfRange);
  uint32_t unknown = 77;
  TEST_ASSERT_TRUE(controller->saveFixture(unknown, 1, dimmerAt(300)) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, dimmerAt(300, "Moved")) == EditResult::Ok);
  restart();
  const size_t index = controller->show().findFixture(id);
  TEST_ASSERT_EQUAL_UINT16(300, controller->show().patch.address(index).number());
  TEST_ASSERT_EQUAL_STRING("Moved", controller->show().fixtures[index].name.c_str());
  TEST_ASSERT_EQUAL_UINT32(2, controller->show().fixtures[index].revision);
}

// Lets every scene of a pair have its own fixtures instead of groups.
static void useSingleFixtures(uint32_t sceneId) {
  const size_t index = controller->show().findScene(sceneId);
  auto scene = std::make_unique<Scene>(controller->show().scenes[index]);
  const SceneTarget target = scene->targets[0];
  scene->targetCount = 4;
  for (uint32_t i = 0; i < 4; ++i) {
    scene->targets[i] = target;
    scene->targets[i].isGroup = false;
    scene->targets[i].id = i + 1;
  }
  TEST_ASSERT_TRUE(controller->saveScene(sceneId, controller->show().sceneInfo[index].revision,
                                         *scene) == EditResult::Ok);
}

static void test_deleted_fixture_leaves_all_scenes() {
  for (const uint32_t id : {1U, 4U}) useSingleFixtures(id);
  controller->renderFrame(0);
  controller->renderFrame(3000);
  TEST_ASSERT_EQUAL_UINT8(255, controller->renderFrame(3025).get(0));
  TEST_ASSERT_TRUE(controller->deleteFixture(1) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteFixture(1) == EditResult::NotFound);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(3050).get(0));
  for (const size_t i : {0U, 3U}) {
    TEST_ASSERT_EQUAL_UINT8(3, controller->show().scenes[i].targetCount);
    TEST_ASSERT_EQUAL_UINT32(3, controller->show().sceneInfo[i].revision);
  }
  TEST_ASSERT_EQUAL_UINT32(1, controller->show().sceneInfo[1].revision);  // only has groups
  // A new fixture takes the free place, but does not join the scenes.
  TEST_ASSERT_EQUAL_UINT32(25, addFixture(1));
  controller->renderFrame(3075);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(9000).get(0));
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(0, ScenePart::Brightness));
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_UINT8(3, controller->show().scenes[0].targetCount);
}

static void test_scene_edits() {
  controller->renderFrame(0);
  controller->renderFrame(3000);
  auto scene = std::make_unique<Scene>(controller->show().scenes[3]);
  scene->targets[0].base.set(Capability::Dimmer, 0x8000);
  uint32_t id = 4;
  TEST_ASSERT_TRUE(controller->saveScene(id, 9, *scene) == EditResult::Conflict);
  TEST_ASSERT_TRUE(controller->saveScene(id, 1, *scene) == EditResult::Ok);
  controller->renderFrame(3025);  // the running scene changes at once
  TEST_ASSERT_EQUAL_HEX8(0x80, controller->renderFrame(4000).get(0));

  id = 1;
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(25, id);
  TEST_ASSERT_EQUAL_STRING("Sunset 2", controller->show().scenes[24].name.c_str());
  TEST_ASSERT_EQUAL_UINT32(1, layer(0, ScenePart::Color));  // a copy does not start
  TEST_ASSERT_TRUE(controller->startScene(id) == EditResult::Ok);
  controller->renderFrame(4025);
  TEST_ASSERT_EQUAL_UINT32(25, layer(0, ScenePart::Color));
  while (controller->show().sceneCount < kMaxScenes) {
    uint32_t copy = 2;
    TEST_ASSERT_TRUE(controller->duplicateScene(copy) == EditResult::Ok);
  }
  uint32_t copy = 2;
  TEST_ASSERT_TRUE(controller->duplicateScene(copy) == EditResult::Full);
}

static void test_copy_name_is_not_cut_inside_a_character() {
  auto scene = std::make_unique<Scene>(controller->show().scenes[0]);
  scene->name.set("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaü!");  // 29 letters, then two bytes
  uint32_t id = 1;
  TEST_ASSERT_TRUE(controller->saveScene(id, 1, *scene) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::Ok);
  TEST_ASSERT_EQUAL_STRING("aaaaaaaaaaaaaaaaaaaaaaaaaaaaa 2",
                           controller->show().scenes[24].name.c_str());
}

static void test_deleting_scenes_while_they_play() {
  TEST_ASSERT_TRUE(controller->startScene(3) == EditResult::Ok);
  controller->renderFrame(0);
  controller->renderFrame(5000);
  // Another one: the active scenes stay.
  TEST_ASSERT_TRUE(controller->deleteScene(1) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(3, layer(0, ScenePart::Color));
  controller->renderFrame(5025);
  // An active one: the light goes on without it. Both before the next frame.
  TEST_ASSERT_TRUE(controller->deleteScene(3) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteScene(2) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(0, ScenePart::Color));
  TEST_ASSERT_EQUAL_UINT32(4, layer(0, ScenePart::Brightness));
  controller->renderFrame(5050);
  const Universe& universe = controller->renderFrame(9000);
  for (size_t channel = 0; channel < 4; ++channel) {
    TEST_ASSERT_EQUAL_UINT8(255, universe.get(channel));  // white
  }
  for (uint32_t id = 4; id <= 24; ++id) {
    TEST_ASSERT_TRUE(controller->deleteScene(id) == EditResult::Ok);
  }
  controller->renderFrame(9025);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(12000).get(0));
  restart();  // no sample show, because the settings exist
  TEST_ASSERT_EQUAL_size_t(0, controller->show().sceneCount);
  TEST_ASSERT_TRUE(controller->live().layers.fixtures == LayerTable().fixtures);
}

// A complete scene also takes what is added to it, a partial one does not.
static void test_edited_scene_takes_its_new_layers() {
  auto scene = std::make_unique<Scene>(controller->show().scenes[0]);
  scene->control(ScenePart::Movement);
  uint32_t id = 1;
  TEST_ASSERT_TRUE(controller->saveScene(id, 1, *scene) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(1, layer(2, ScenePart::Movement));
  TEST_ASSERT_TRUE(controller->startScene(7) == EditResult::Ok);
  scene->control(ScenePart::Brightness);
  TEST_ASSERT_TRUE(controller->saveScene(id, 2, *scene) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(7, layer(2, ScenePart::Movement));
  TEST_ASSERT_EQUAL_UINT32(4, layer(2, ScenePart::Brightness));
  // It loses what it no longer controls.
  scene->control(ScenePart::Color, false);
  TEST_ASSERT_TRUE(controller->saveScene(id, 3, *scene) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(0, ScenePart::Color));
  scene->parts.fill(false);
  TEST_ASSERT_TRUE(controller->saveScene(id, 4, *scene) == EditResult::Invalid);
}

static void test_settings_are_saved() {
  EngineConfig config = controller->show().config;
  config.tempoSpeed.smoothingMs = 700;
  config.automation = {10000, 20000, 0, 0.25F, false};
  TEST_ASSERT_TRUE(controller->saveSettings(5, config) == EditResult::Conflict);
  TEST_ASSERT_TRUE(controller->saveSettings(1, config) == EditResult::Ok);
  restart();
  TEST_ASSERT_EQUAL_UINT32(700, controller->show().config.tempoSpeed.smoothingMs);
  TEST_ASSERT_EQUAL_UINT32(10000, controller->show().config.automation.minLookMs);
  TEST_ASSERT_EQUAL_UINT32(20000, controller->show().config.automation.maxLookMs);
  TEST_ASSERT_EQUAL_UINT32(0, controller->show().config.automation.variationMs);
  TEST_ASSERT_EQUAL_FLOAT(0.25F, controller->show().config.automation.minSoundChange);
  TEST_ASSERT_FALSE(controller->show().config.automation.followEnergy);
  TEST_ASSERT_EQUAL_UINT32(2, controller->live().revisions.settings);
}

// --- Storage ---

static void test_live_state_is_restored() {
  LiveChange change;
  change.master = 0.3F;
  change.speed = 2.5F;
  change.blackout = true;
  controller->change(change);
  // A mixture: every part comes from somewhere else, also within a group.
  TEST_ASSERT_TRUE(controller->startScene(2) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->startScene(3, 2) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->clearPart(ScenePart::Brightness, 1) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->clearPart(ScenePart::Movement) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->startScene(99) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->startScene(1, 99) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->clearPart(ScenePart::Color, 99) == EditResult::NotFound);
  const std::string before = storage.live();
  TEST_ASSERT_TRUE(controller->saveLiveState(1000));  // too early
  TEST_ASSERT_EQUAL_STRING(before.c_str(), storage.live().c_str());
  TEST_ASSERT_TRUE(controller->saveLiveState(2000));
  TEST_ASSERT_TRUE(storage.live().find(R"("layers":[[1,2,0,null,null],[2,2,0,null,null],[3,3,4,null,19],)"
                                       R"([4,3,4,null,19]])") != std::string::npos);
  const LayerTable layers = controller->live().layers;
  restart();
  TEST_ASSERT_TRUE(layers.fixtures == controller->live().layers.fixtures);
  TEST_ASSERT_EQUAL_FLOAT(0.3F, controller->live().master);
  TEST_ASSERT_EQUAL_FLOAT(2.5F, controller->live().speed);
  TEST_ASSERT_TRUE(controller->live().blackout);
  controller->renderFrame(0);
  TEST_ASSERT_TRUE(layers.fixtures == controller->live().layers.fixtures);
}

static void test_damaged_layers() {
  const auto liveWith = [](const std::string& layers) {
    return "{\"layers\":" + layers + R"(,"master":0.5,"speed":1,"blackout":false,"nextId":25})";
  };
  // Whatever no longer exists is ignored.
  storage.live() = liveWith("[[99,1,4,7],[1,99,4,7],[2,4,1,null],[3,0,0,0]]");
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_FLOAT(0.5F, controller->live().master);
  const LayerTable::Row spot = {LayerTable::kNone, 4, LayerTable::kNone};
  TEST_ASSERT_TRUE(spot == controller->live().layers.fixtures[0]);
  TEST_ASSERT_TRUE(LayerTable::Row{} == controller->live().layers.fixtures[1]);
  const LayerTable::Row head = {LayerTable::kNone, LayerTable::kOff, LayerTable::kNone};
  TEST_ASSERT_TRUE(head == controller->live().layers.fixtures[2]);
  storage.live() = liveWith("[]");  // everything was ended
  restart();
  TEST_ASSERT_TRUE(controller->live().layers.fixtures == LayerTable().fixtures);

  size_t broken = 0;
  for (const char* bad : {"{}", "1", "[1]", "[[]]", "[[1,1,4]]", "[[1,1,4,7,1,1]]", "[[1,1,4,7,-1]]", "[[1,1,4,-7]]",
                          "[[1,1,4,\"7\"]]", "[[null,1,4,7]]", "[[1,1.5,4,7]]"}) {
    storage.live() = liveWith(bad);
    restart();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(++broken, storage.broken.size(), bad);
    TEST_ASSERT_EQUAL_UINT32(1, layer(0, ScenePart::Color));  // the first scenes start
    TEST_ASSERT_EQUAL_UINT32(7, layer(2, ScenePart::Movement));
  }
}

// Until version 14, the gobo belonged to the color.
static void test_gobo_moves_from_the_color_to_the_beam() {
  const auto set = [](const char* base) {
    std::string& text = storage.documents[{StorageKind::Scene, 2}];
    text = replaced(text, R"("group":2,"base":{})", base);
  };
  set(R"("group":2,"base":{"gobo":7})");
  storage.live() =
      R"({"layers":[[1,2,4,null],[3,2,4,7],[4,1,4,7]],"master":1,"speed":1,"blackout":false,"nextId":19})";
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  const Show& show = controller->show();
  TEST_ASSERT_FALSE(show.scenes[0].controls(ScenePart::Beam));
  TEST_ASSERT_TRUE(show.scenes[1].controls(ScenePart::Color));
  TEST_ASSERT_TRUE(show.scenes[1].controls(ScenePart::Beam));
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(0, ScenePart::Beam));  // has no gobo
  TEST_ASSERT_EQUAL_UINT32(2, layer(2, ScenePart::Beam));
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(3, ScenePart::Beam));
  restart();  // the scene was not saved again
  TEST_ASSERT_TRUE(controller->show().scenes[1].controls(ScenePart::Beam));
  TEST_ASSERT_EQUAL_UINT32(2, layer(2, ScenePart::Beam));
}

static void test_ids_are_not_reused() {
  const uint32_t id = addFixture(100);
  controller->deleteFixture(id);
  controller->saveLiveState(0, true);
  restart();
  TEST_ASSERT_EQUAL_UINT32(id + 1, addFixture(100));
}

static void test_damaged_documents_are_set_aside() {
  storage.scene(2).resize(storage.scene(2).size() / 2);
  storage.fixture(4) = "";
  storage.group(1) = "?";
  storage.live() = "[]";
  storage.documents[{StorageKind::Settings, 0}] = std::string(kMaxJsonBytes + 1, ' ');
  restart();
  TEST_ASSERT_EQUAL_size_t(5, storage.broken.size());
  TEST_ASSERT_EQUAL_size_t(23, controller->show().sceneCount);
  TEST_ASSERT_EQUAL_size_t(3, controller->show().patch.size());
  // The other scenes work without the lost fixture and group.
  TEST_ASSERT_EQUAL_UINT8(1, controller->show().scenes[0].targetCount);
  TEST_ASSERT_EQUAL_UINT8(1, controller->show().groups[0].fixtureCount);
  TEST_ASSERT_EQUAL_UINT32(1, layer(2, ScenePart::Color));
}

static void test_failing_storage_changes_nothing() {
  useSingleFixtures(1);
  useSingleFixtures(2);
  storage.writesUntilFailure = 0;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, dimmerAt(100)) == EditResult::StorageFailed);
  id = 1;
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::StorageFailed);
  TEST_ASSERT_TRUE(controller->deleteScene(1) == EditResult::StorageFailed);
  TEST_ASSERT_TRUE(controller->saveSettings(1, EngineConfig()) == EditResult::StorageFailed);
  TEST_ASSERT_FALSE(controller->saveLiveState(5000));
  TEST_ASSERT_TRUE(controller->deleteGroup(2) == EditResult::StorageFailed);
  storage.writesUntilFailure = 1;  // fails in the middle
  TEST_ASSERT_TRUE(controller->deleteFixture(1) == EditResult::StorageFailed);
  TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  TEST_ASSERT_EQUAL_size_t(24, controller->show().sceneCount);
  TEST_ASSERT_EQUAL_UINT8(4, controller->show().scenes[0].targetCount);
  TEST_ASSERT_EQUAL_UINT32(1, layer(0, ScenePart::Color));
  storage.writesUntilFailure = 100;
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());

  storage.failReads = true;
  TEST_ASSERT_FALSE(std::make_unique<Controller>()->open(storage));
}

// The light continues, but the storage stays as it is.
static void check_nothing_is_saved(StorageState state) {
  const auto documents = storage.documents;
  controller = std::make_unique<Controller>();
  const std::string sample = show();
  TEST_ASSERT_FALSE(controller->open(storage));
  storage.failReads = false;
  TEST_ASSERT_TRUE(controller->storageState() == state);
  TEST_ASSERT_FALSE(controller->savesShow());
  TEST_ASSERT_EQUAL_STRING(sample.c_str(), show().c_str());
  TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  controller->renderFrame(0);
  TEST_ASSERT_TRUE(controller->renderFrame(4000).get(0) > 0);
  TEST_ASSERT_EQUAL_UINT32(25, addFixture(100));
  uint32_t id = 1;
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteScene(2) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->saveLiveState(100000, true));
  TEST_ASSERT_TRUE(documents == storage.documents);
  TEST_ASSERT_TRUE(storage.broken.empty());
}

static void test_unreadable_storage_is_not_touched() {
  storage.failReads = true;
  check_nothing_is_saved(StorageState::Unreadable);
}

static void test_newer_format_is_not_touched() {
  auto& format = storage.documents[{StorageKind::Format, 0}];
  for (const std::string& content : {std::string("{\"format\":18}"), std::string("{\"format\":0}"),
                                    std::string("{}"), std::string("?"), std::string(),
                                    std::string(kMaxJsonBytes + 1, ' ')}) {
    format = content;
    check_nothing_is_saved(StorageState::Newer);
  }
  format = "{\"format\":17,\"later\":true}";
  restart();
  TEST_ASSERT_TRUE(controller->storageState() == StorageState::Ok);
}

static void test_older_format_is_not_touched() {
  const MemoryStorage::Key format{StorageKind::Format, 0};
  for (const char* content : {"{\"format\":3}", "{\"format\":1}"}) {
    storage.documents[format] = content;
    check_nothing_is_saved(StorageState::Older);
  }
  // The first versions did not write it.
  storage.documents.erase(format);
  check_nothing_is_saved(StorageState::Older);
  for (const StorageKind kind : {StorageKind::Fixture, StorageKind::Group, StorageKind::Settings}) {
    storage = MemoryStorage();
    storage.documents[{kind, 1}] = "{}";
    if (kind == StorageKind::Settings) storage.documents = {{{kind, 0}, "{}"}};
    check_nothing_is_saved(StorageState::Older);
  }
}

// Nobody knows how many degrees the shares of the movement range were.
static void test_movements_from_format_9_get_the_usual_place() {
  static Scene scene;
  const std::string old = replaced(replaced(kScene, "\"center\":[-12.5,45]", "\"center\":[0.3,0.7]"),
                                   "\"size\":[15.25,10]", "\"radius\":[0.1,0.05]");
  TEST_ASSERT_TRUE(readsScene(old, scene));
  const Movement& movement = scene.movements[0];
  TEST_ASSERT_EQUAL_FLOAT(0.0F, movement.center.pan);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, movement.center.tilt);
  TEST_ASSERT_EQUAL_FLOAT(15.0F, movement.width);
  TEST_ASSERT_EQUAL_FLOAT(15.0F, movement.height);
  // Everything else stays.
  TEST_ASSERT_TRUE(movement.spread == Spread::Row);
  TEST_ASSERT_EQUAL_UINT16(16, movement.beatsPerCycle);
  for (const char* bad : {"\"radius\":[0.1]", "\"radius\":[0.1,1.1]", "\"radius\":null"}) {
    TEST_ASSERT_FALSE_MESSAGE(readsScene(replaced(old, "\"radius\":[0.1,0.05]", bad), scene), bad);
  }
}

static void test_format_4_is_still_read() {
  uint32_t id = 4;
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::Ok);
  const std::string before = show();
  auto& format = storage.documents[{StorageKind::Format, 0}];
  format = "{\"format\":4}";
  storage.writesUntilFailure = 0;
  check_nothing_is_saved(StorageState::Unreadable);
  TEST_ASSERT_EQUAL_STRING("{\"format\":4}", format.c_str());
  storage.writesUntilFailure = 100;
  restart();
  TEST_ASSERT_EQUAL_STRING(before.c_str(), show().c_str());
  TEST_ASSERT_EQUAL_STRING("{\"format\":17}", format.c_str());
  TEST_ASSERT_TRUE(storage.broken.empty());
}

// The power can fail after every document.
static void test_interrupted_first_start_is_completed() {
  const std::string sample = show();
  for (int writes = 0; writes < 30; ++writes) {
    storage = MemoryStorage();
    storage.writesUntilFailure = writes;
    TEST_ASSERT_FALSE(std::make_unique<Controller>()->open(storage));
    TEST_ASSERT_EQUAL_size_t(static_cast<size_t>(writes), storage.documents.size());
    storage.writesUntilFailure = 100;
    restart();
    TEST_ASSERT_EQUAL_STRING(sample.c_str(), show().c_str());
    TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  }
}

static void test_show_without_settings_is_not_replaced() {
  uint32_t id = 1;
  TEST_ASSERT_TRUE(controller->duplicateScene(id) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteScene(1) == EditResult::Ok);
  storage.documents.erase({StorageKind::Settings, 0});
  storage.documents.erase({StorageKind::Live, 0});
  restart();
  TEST_ASSERT_EQUAL_size_t(24, controller->show().sceneCount);
  TEST_ASSERT_EQUAL_UINT32(2, controller->show().sceneInfo[0].id);
}

static void restartQuiet() {
  controller = std::make_unique<Controller>();
  LiveSavePolicy policy;
  policy.quietMs = 10000;
  TEST_ASSERT_TRUE(controller->open(storage, policy));
}

static void test_live_state_waits_until_nobody_operates() {
  // The clock overflows during the test.
  const uint32_t start = 0xFFFFFFFFU - 12000U;
  restartQuiet();
  const std::string before = storage.live();
  LiveChange change;
  for (uint32_t i = 0; i < 5; ++i) {
    change.master = 0.1F * static_cast<float>(i + 1);
    controller->change(change);
    TEST_ASSERT_TRUE(controller->saveLiveState(start + i * 9000));
  }
  const uint32_t last = start + 4 * 9000;
  controller->saveLiveState(last + 9999);
  TEST_ASSERT_EQUAL_STRING(before.c_str(), storage.live().c_str());
  storage.writesUntilFailure = 0;
  TEST_ASSERT_FALSE(controller->saveLiveState(last + 10000));
  storage.writesUntilFailure = 1;  // only one more, so nothing is written twice
  TEST_ASSERT_TRUE(controller->saveLiveState(last + 10250));
  TEST_ASSERT_EQUAL_STRING(before.c_str(), storage.live().c_str());
  TEST_ASSERT_TRUE(controller->saveLiveState(last + 20000));
  TEST_ASSERT_TRUE(controller->saveLiveState(last + 90000));
  restartQuiet();
  TEST_ASSERT_EQUAL_FLOAT(0.5F, controller->live().master);
}

static void test_quiet_policy_saves_scenes_that_were_chosen() {
  restartQuiet();
  controller->saveLiveState(0);
  const std::string before = storage.live();
  TEST_ASSERT_TRUE(controller->startScene(2) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->saveLiveState(1000));
  TEST_ASSERT_EQUAL_STRING(before.c_str(), storage.live().c_str());
  TEST_ASSERT_TRUE(controller->saveLiveState(11000));
  TEST_ASSERT_TRUE(controller->clearPart(ScenePart::Brightness) == EditResult::Ok);
  // Frames alone do not count as an operation.
  for (uint32_t now = 0; now < 5000; now += 25) controller->renderFrame(now);
  TEST_ASSERT_TRUE(controller->saveLiveState(11000, true));
  storage.writesUntilFailure = 0;
  for (uint32_t now = 5000; now < 9000; now += 25) controller->renderFrame(now);
  TEST_ASSERT_TRUE(controller->saveLiveState(99000));
  storage.writesUntilFailure = 100;
  restartQuiet();
  TEST_ASSERT_EQUAL_UINT32(2, layer(0, ScenePart::Color));
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kOff, layer(0, ScenePart::Brightness));
}

static void test_quiet_policy_does_not_reuse_ids() {
  restartQuiet();
  const uint32_t id = addFixture(100);
  controller->deleteFixture(id);
  controller->saveLiveState(0);
  TEST_ASSERT_TRUE(controller->saveLiveState(10000));
  restartQuiet();
  TEST_ASSERT_EQUAL_UINT32(id + 1, addFixture(100));
}

// --- Groups ---

static FixtureGroup groupOf(std::initializer_list<size_t> fixtures, const char* name = "Group") {
  FixtureGroup group;
  group.name.set(name);
  for (const size_t fixture : fixtures) TEST_ASSERT_TRUE(group.add(fixture));
  return group;
}

static uint32_t addGroup(const FixtureGroup& group) {
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveGroup(id, 0, group) == EditResult::Ok);
  return id;
}

static void test_group_keeps_the_order_of_its_fixtures() {
  FixtureGroup group = groupOf({3, 0, 63, 2});
  TEST_ASSERT_FALSE(group.add(0));  // already there
  TEST_ASSERT_FALSE(group.add(kMaxFixtures));
  group.remove(0);
  group.remove(1);  // was not there
  TEST_ASSERT_EQUAL_UINT8(3, group.fixtureCount);
  TEST_ASSERT_EQUAL_UINT8(3, group.fixtures[0]);
  TEST_ASSERT_EQUAL_UINT8(63, group.fixtures[1]);
  TEST_ASSERT_EQUAL_UINT8(2, group.fixtures[2]);
  TEST_ASSERT_TRUE(group.contains(63));
  TEST_ASSERT_FALSE(group.contains(0));
  for (size_t i = 0; i < kMaxFixtures; ++i) group.add(i);
  TEST_ASSERT_EQUAL_UINT8(kMaxFixtures, group.fixtureCount);
}

static void test_groups_survive_a_restart() {
  const uint32_t heads = addGroup(groupOf({3, 2}, "Heads"));
  const uint32_t all = addGroup(groupOf({0, 1, 2, 3}, "All"));  // overlaps
  const uint32_t empty = addGroup(groupOf({}, "Empty"));
  TEST_ASSERT_EQUAL_UINT32(25, heads);
  TEST_ASSERT_EQUAL_STRING(R"({"id":25,"revision":1,"name":"Heads","fixtures":[4,3]})",
                           storage.group(heads).c_str());
  restart();
  const Show& loaded = controller->show();
  TEST_ASSERT_EQUAL_size_t(5, loaded.groupCount);
  TEST_ASSERT_EQUAL_size_t(3, loaded.findGroup(all));
  TEST_ASSERT_EQUAL_size_t(4, loaded.findGroup(empty));
  TEST_ASSERT_EQUAL_STRING("Heads", loaded.groups[2].name.c_str());
  TEST_ASSERT_EQUAL_UINT8(2, loaded.groups[2].fixtureCount);
  TEST_ASSERT_EQUAL_UINT8(3, loaded.groups[2].fixtures[0]);
  TEST_ASSERT_EQUAL_UINT8(0, loaded.groups[4].fixtureCount);
  TEST_ASSERT_EQUAL_UINT32(empty + 1, addFixture(100));  // ids stay unique
}

static void test_group_edits() {
  uint32_t id = addGroup(groupOf({0, 1}));
  const uint32_t revision = controller->live().revisions.groups;
  TEST_ASSERT_TRUE(controller->saveGroup(id, 9, groupOf({2})) == EditResult::Conflict);
  TEST_ASSERT_TRUE(controller->saveGroup(id, 1, groupOf({63})) == EditResult::Invalid);
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revisions.groups);
  TEST_ASSERT_TRUE(controller->saveGroup(id, 1, groupOf({2}, "New")) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(revision + 1, controller->live().revisions.groups);
  TEST_ASSERT_EQUAL_UINT32(2, controller->show().groupInfo[2].revision);
  TEST_ASSERT_EQUAL_STRING("New", controller->show().groups[2].name.c_str());

  uint32_t last = 0;
  while (controller->show().groupCount < kMaxGroups) last = addGroup(groupOf({1}));
  uint32_t none = 0;
  TEST_ASSERT_TRUE(controller->saveGroup(none, 0, groupOf({})) == EditResult::Full);
  TEST_ASSERT_TRUE(controller->deleteGroup(id) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteGroup(id) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->saveGroup(id, 2, groupOf({})) == EditResult::NotFound);
  TEST_ASSERT_EQUAL_size_t(kMaxGroups - 2, controller->show().findGroup(last));
  controller->saveLiveState(0, true);
  restart();
  TEST_ASSERT_EQUAL_size_t(kMaxGroups - 1, controller->show().groupCount);
  TEST_ASSERT_EQUAL_UINT32(last + 1, addGroup(groupOf({})));
}

static void test_deleted_fixture_leaves_all_groups() {
  addGroup(groupOf({2, 1, 0}));
  addGroup(groupOf({0}));
  TEST_ASSERT_TRUE(controller->deleteFixture(2) == EditResult::Ok);
  // The next fixture takes the free index, but not the place in the group.
  addFixture(100);
  for (int round = 0; round < 2; ++round) {
    const Show& show = controller->show();
    TEST_ASSERT_EQUAL_UINT8(2, show.groups[2].fixtureCount);
    TEST_ASSERT_EQUAL_UINT32(3, show.fixtures[show.groups[2].fixtures[0]].id);
    TEST_ASSERT_EQUAL_UINT32(1, show.fixtures[show.groups[2].fixtures[1]].id);
    TEST_ASSERT_EQUAL_UINT32(2, show.groupInfo[2].revision);
    TEST_ASSERT_EQUAL_UINT32(1, show.groupInfo[3].revision);  // did not contain it
    restart();
  }
  TEST_ASSERT_TRUE(storage.broken.empty());
}

static void test_failing_storage_does_not_change_groups() {
  const uint32_t id = addGroup(groupOf({0, 1}));
  uint32_t same = id;
  storage.writesUntilFailure = 0;
  TEST_ASSERT_TRUE(controller->saveGroup(same, 1, groupOf({})) == EditResult::StorageFailed);
  TEST_ASSERT_TRUE(controller->deleteGroup(id) == EditResult::StorageFailed);
  // The groups are written, but the fixture cannot be removed.
  storage.writesUntilFailure = 2;
  TEST_ASSERT_TRUE(controller->deleteFixture(1) == EditResult::StorageFailed);
  TEST_ASSERT_EQUAL_UINT8(2, controller->show().groups[2].fixtureCount);
  storage.writesUntilFailure = 100;
  restart();
  TEST_ASSERT_EQUAL_size_t(4, controller->show().patch.size());
  TEST_ASSERT_EQUAL_UINT8(1, controller->show().groups[2].fixtureCount);
}

static void test_damaged_groups_are_set_aside() {
  const uint32_t id = addGroup(groupOf({0, 1}));
  const std::string good = storage.group(id);
  size_t broken = 0;
  for (const std::string& bad :
       {good.substr(0, good.size() - 1), good.substr(0, good.size() / 2), std::string(),
        std::string("[]"), std::string(R"({"name":"A"})"), std::string(R"({"fixtures":[]})"),
        std::string(R"({"name":"","fixtures":[]})"), std::string(R"({"name":1,"fixtures":[]})"),
        std::string(R"({"name":"A","fixtures":{}})"), std::string(R"({"name":"A","fixtures":["1"]})"),
        std::string(R"({"name":"A","fixtures":[-1]})"), std::string(R"({"name":"A","fixtures":[1.5]})"),
        std::string(R"({"name":"A","fixtures":[1,1]})"),
        std::string(R"({"name":"A","fixtures":[],"more":1})")}) {
    storage.group(id) = bad;
    restart();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(2, controller->show().groupCount, bad.c_str());
    TEST_ASSERT_EQUAL_size_t(++broken, storage.broken.size());
    TEST_ASSERT_EQUAL_STRING(bad.c_str(), storage.broken.back().c_str());
  }
  // A missing fixture is no damage.
  storage.group(id) = R"({"name":"A","fixtures":[99,2]})";
  restart();
  TEST_ASSERT_EQUAL_UINT8(1, controller->show().groups[2].fixtureCount);
  TEST_ASSERT_EQUAL_UINT8(1, controller->show().groups[2].fixtures[0]);
}

static void test_show_with_groups_is_not_replaced() {
  storage = MemoryStorage();
  storage.documents[{StorageKind::Format, 0}] = "{\"format\":4}";
  storage.group(7) = R"({"name":"Mine","fixtures":[]})";
  restart();
  TEST_ASSERT_EQUAL_size_t(1, controller->show().groupCount);
  TEST_ASSERT_EQUAL_size_t(0, controller->show().sceneCount);
}

static void test_deleted_group_leaves_all_scenes() {
  controller->renderFrame(0);
  controller->renderFrame(3000);
  TEST_ASSERT_TRUE(controller->deleteGroup(1) == EditResult::Ok);
  for (int round = 0; round < 2; ++round) {
    const Show& current = controller->show();
    for (const size_t i : {0U, 1U, 2U, 3U, 4U, 5U}) {
      TEST_ASSERT_EQUAL_UINT8(1, current.scenes[i].targetCount);
      TEST_ASSERT_EQUAL_UINT32(2, current.scenes[i].targets[0].id);
      TEST_ASSERT_EQUAL_UINT32(2, current.sceneInfo[i].revision);
    }
    TEST_ASSERT_EQUAL_UINT32(1, current.sceneInfo[6].revision);
    TEST_ASSERT_TRUE(LayerTable::Row{} == controller->live().layers.fixtures[0]);
    TEST_ASSERT_EQUAL_UINT32(1, layer(2, ScenePart::Color));
    controller->saveLiveState(0, true);
    restart();
  }
  controller->renderFrame(0);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(5000).get(0));
}

// Fixtures that are added to a group show the same, others are not affected.
static void test_new_member_joins_the_running_scenes() {
  const uint32_t id = addFixture(100);
  uint32_t spots = 1;
  TEST_ASSERT_TRUE(controller->startScene(2, 1) == EditResult::Ok);
  controller->renderFrame(0);
  controller->renderFrame(3000);
  TEST_ASSERT_TRUE(controller->saveGroup(spots, 1, groupOf({0, 1, 4})) == EditResult::Ok);
  TEST_ASSERT_EQUAL_size_t(4, controller->show().findFixture(id));
  TEST_ASSERT_EQUAL_UINT32(LayerTable::kNone, layer(4, ScenePart::Color));  // only has a dimmer
  TEST_ASSERT_EQUAL_UINT32(4, layer(4, ScenePart::Brightness));
  TEST_ASSERT_EQUAL_UINT32(1, layer(2, ScenePart::Color));
  controller->renderFrame(3025);
  TEST_ASSERT_EQUAL_UINT8(255, controller->renderFrame(5000).get(99));
  // Whoever leaves the group goes dark.
  TEST_ASSERT_TRUE(controller->saveGroup(spots, 2, groupOf({0, 1})) == EditResult::Ok);
  controller->renderFrame(5025);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(9000).get(99));
}

// Names and ids that need many characters.
static void test_largest_group_fits() {
  for (const uint32_t id : {1U, 2U, 3U, 4U}) controller->deleteFixture(id);
  FixtureGroup group = groupOf({}, "");
  group.name.set(std::string(Name::kMaxBytes, '"'));
  for (uint32_t i = 0; i < kMaxFixtures; ++i) {
    addFixture(i + 1);
    TEST_ASSERT_TRUE(group.add(i));
  }
  const uint32_t id = addGroup(group);
  TEST_ASSERT_TRUE(storage.group(id).size() < 1000);
  restart();
  TEST_ASSERT_EQUAL_UINT8(kMaxFixtures, controller->show().groups[2].fixtureCount);
}

// --- Audio source ---

class FakeAudioSources : public AudioSources {
 public:
  bool isAvailable() const override { return true; }
  bool get(size_t index, AudioSource& source) const override {
    if (index >= 2) return false;
    source = {};
    source.id.set(index == 0 ? "line" : "player");
    source.name.set(index == 0 ? "Line in" : "Speakers");
    source.kind = index == 0 ? AudioSourceKind::Input : AudioSourceKind::Playback;
    return true;
  }
  void select(std::string_view id) override { selected = id; }
  AudioState state() const override { return current; }
  uint32_t revision() const override { return 1; }
  void read(AudioFeatures& features) const override { features = heard; }

  std::string selected;
  AudioState current = AudioState::Running;
  AudioFeatures heard;
};

static void test_audio_source_replaces_the_simulation() {
  FakeAudioSources sources;
  sources.heard.silence = false;
  sources.heard.level = 0.25F;
  controller = std::make_unique<Controller>();
  controller->setAudioSources(sources);
  FrameSnapshot frame;
  controller->renderFrame(0);
  controller->copyFrame(frame);
  TEST_ASSERT_EQUAL_FLOAT(120.0F, frame.audio.bpm);
  TEST_ASSERT_TRUE(controller->live().audioState == AudioState::Simulated);

  TEST_ASSERT_TRUE(controller->selectAudioSource("other") == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->live().audioSource.id.isEmpty());
  TEST_ASSERT_TRUE(controller->selectAudioSource("line") == EditResult::Ok);
  TEST_ASSERT_EQUAL_STRING("line", sources.selected.c_str());
  controller->renderFrame(25);
  controller->copyFrame(frame);
  TEST_ASSERT_EQUAL_FLOAT(0.25F, frame.audio.level);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, frame.audio.bpm);
  TEST_ASSERT_TRUE(controller->live().audioState == AudioState::Running);

  // A lost source is reported and never replaced by the simulation.
  const uint32_t revision = controller->live().revisions.any;
  sources.current = AudioState::Missing;
  sources.heard = {};
  controller->renderFrame(50);
  controller->copyFrame(frame);
  TEST_ASSERT_TRUE(frame.audio.silence);
  TEST_ASSERT_TRUE(controller->live().audioState == AudioState::Missing);
  TEST_ASSERT_GREATER_THAN_UINT32(revision, controller->live().revisions.any);

  TEST_ASSERT_TRUE(controller->selectAudioSource("") == EditResult::Ok);
  TEST_ASSERT_EQUAL_STRING("", sources.selected.c_str());
  controller->renderFrame(75);
  controller->copyFrame(frame);
  TEST_ASSERT_EQUAL_FLOAT(120.0F, frame.audio.bpm);
}

static void test_frame_shows_the_tempo_of_the_light() {
  FakeAudioSources sources;
  sources.heard.silence = false;
  sources.heard.bpm = 128.0F;
  sources.heard.bpmConfidence = 1.0F;
  controller = std::make_unique<Controller>();
  controller->setAudioSources(sources);
  TEST_ASSERT_TRUE(controller->selectAudioSource("line") == EditResult::Ok);
  uint32_t now = 0;
  const auto shownBpm = [&] {
    FrameSnapshot frame;
    controller->renderFrame(now += 25);
    controller->copyFrame(frame);
    return frame.audio.bpm;
  };
  TEST_ASSERT_EQUAL_FLOAT(128.0F, shownBpm());
  sources.heard.bpm = sources.heard.bpmConfidence = 0.0F;  // a break without a beat
  TEST_ASSERT_EQUAL_FLOAT(128.0F, shownBpm());
  // Another source has another tempo, even if it is never silent.
  TEST_ASSERT_TRUE(controller->selectAudioSource("player") == EditResult::Ok);
  TEST_ASSERT_EQUAL_FLOAT(0.0F, shownBpm());
}

static void test_audio_source_is_saved() {
  FakeAudioSources sources;
  {
    controller = std::make_unique<Controller>();
    controller->setAudioSources(sources);
    TEST_ASSERT_TRUE(controller->open(storage));
    TEST_ASSERT_TRUE(controller->selectAudioSource("player") == EditResult::Ok);
    TEST_ASSERT_TRUE(controller->saveLiveState(0, true));
  }
  sources.selected.clear();
  {
    controller = std::make_unique<Controller>();
    controller->setAudioSources(sources);
    TEST_ASSERT_TRUE(controller->open(storage));
    TEST_ASSERT_EQUAL_STRING("player", sources.selected.c_str());
    const AudioSource source = controller->live().audioSource;
    TEST_ASSERT_TRUE(source.name.view() == "Speakers");
    TEST_ASSERT_TRUE(source.kind == AudioSourceKind::Playback);
  }
  // A platform without audio uses the simulation.
  controller = std::make_unique<Controller>();
  TEST_ASSERT_TRUE(controller->open(storage));
  TEST_ASSERT_TRUE(controller->live().audioSource.id.isEmpty());
}

static void test_live_state_without_audio_source_is_valid() {
  FakeAudioSources sources;
  TEST_ASSERT_TRUE(std::make_unique<Controller>()->open(storage));
  std::string& live = storage.live();
  const std::string member = ",\"audioSource\":null";
  const size_t position = live.find(member);
  TEST_ASSERT_TRUE(position != std::string::npos);
  live.erase(position, member.size());  // as in version 5
  controller = std::make_unique<Controller>();
  controller->setAudioSources(sources);
  TEST_ASSERT_TRUE(controller->open(storage));
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_TRUE(controller->live().audioSource.id.isEmpty());

  // Damaged ones are not.
  live.insert(position, ",\"audioSource\":{\"id\":\"line\",\"name\":\"\",\"kind\":\"input\"}");
  TEST_ASSERT_TRUE(std::make_unique<Controller>()->open(storage));
  TEST_ASSERT_EQUAL_size_t(1, storage.broken.size());
}

// --- Automation ---

static void test_automation_is_saved() {
  TEST_ASSERT_FALSE(controller->live().automatic);
  LiveChange change;
  change.automatic = true;
  change.held = PartSet{true, false, true};
  TEST_ASSERT_TRUE(controller->change(change));
  TEST_ASSERT_TRUE(controller->saveLiveState(2000));
  const std::string saved = storage.live();
  restart();
  TEST_ASSERT_TRUE(controller->live().automatic);
  TEST_ASSERT_TRUE((PartSet{true, false, true}) == controller->live().held);

  // Version 6 did not have it.
  const std::string members = R"("automatic":true,"held":["color","movement"],)";
  storage.live() = replaced(saved, members, "");
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_FALSE(controller->live().automatic);
  for (const char* bad : {R"("automatic":1,)", R"("held":["sound"],)", R"("held":{},)",
                          R"("held":["color","color"],)"}) {
    storage.live() = replaced(saved, members, bad);
    storage.broken.clear();
    restart();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, storage.broken.size(), bad);
  }
}

// Flash wears out, so scenes that Uniglow has chosen are not saved.
static void test_quiet_policy_does_not_save_the_automation() {
  restartQuiet();
  LiveChange change;
  change.automatic = true;
  controller->change(change);
  controller->saveLiveState(0);
  controller->saveLiveState(10000);
  const LayerTable before = controller->live().layers;
  storage.writesUntilFailure = 0;
  for (uint32_t now = 0; now < 400000; now += 25) {
    controller->renderFrame(now);
    TEST_ASSERT_TRUE(controller->saveLiveState(10000 + now));
  }
  TEST_ASSERT_FALSE(before.fixtures == controller->live().layers.fixtures);
}

// --- Switches ---

static void test_switch_channels_and_order() {
  ShowSwitch entry;
  TEST_ASSERT_TRUE(entry.add({1, 0, 5}));
  TEST_ASSERT_TRUE(entry.add({2, 0, 5}));
  TEST_ASSERT_FALSE(entry.add({1, 0, 6}));  // twice
  for (uint16_t i = 1; i < kMaxSwitchChannels - 1; ++i) TEST_ASSERT_TRUE(entry.add({1, i, 5}));
  TEST_ASSERT_FALSE(entry.add({3, 0, 5}));  // full
  TEST_ASSERT_TRUE(entry.uses(1));
  entry.removeFixture(1);
  TEST_ASSERT_FALSE(entry.uses(1));
  TEST_ASSERT_EQUAL_UINT8(1, entry.channelCount);
  TEST_ASSERT_TRUE(entry.uses(2));

  SwitchSet set;
  set.set(0, true);
  TEST_ASSERT_FALSE(set.has(0));
  for (uint32_t id = 1; id <= kMaxSwitches + 1; ++id) set.set(id, true);
  set.set(1, true);  // stays the first one
  TEST_ASSERT_FALSE(set.has(kMaxSwitches + 1));
  set.set(2, false);
  set.set(2, false);
  TEST_ASSERT_FALSE(set.has(2));
  set.set(9, true);
  TEST_ASSERT_TRUE((set.ids() == std::array<uint32_t, kMaxSwitches>{1, 3, 4, 5, 9}));
}

static void test_switches_survive_a_restart_but_go_off() {
  const uint32_t machine = addPlain(511, 2);
  const uint32_t fog = addSwitch("Fog", {{machine, 1, 200}});
  const uint32_t strobe = addSwitch("Strobe", {}, SwitchMode::Momentary);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(0).get(511));
  TEST_ASSERT_TRUE(controller->operateSwitch(fog, SwitchAction::On) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT8(200, controller->renderFrame(25).get(511));
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(50).get(510));
  TEST_ASSERT_TRUE(controller->saveLiveState(5000, true));

  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_size_t(2, controller->show().switchCount);
  const ShowSwitch& loaded = controller->show().switches[1];
  TEST_ASSERT_EQUAL_UINT32(strobe, loaded.id);
  TEST_ASSERT_EQUAL_STRING("Strobe", loaded.name.c_str());
  TEST_ASSERT_TRUE(loaded.mode == SwitchMode::Momentary);
  TEST_ASSERT_FALSE(controller->live().switchesOn.has(fog));
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(0).get(511));
  controller->operateSwitch(fog, SwitchAction::On);
  TEST_ASSERT_EQUAL_UINT8(200, controller->renderFrame(25).get(511));
}

// Instead of the usual function: a shutter, a fine channel and a fixed value.
static void test_switch_replaces_the_function_of_a_channel() {
  FixtureDraft draft = plainAt(1, 5);
  draft.profile.mappingCount = 2;
  draft.profile.mappings[0] = {Capability::Shutter, 0};
  draft.profile.mappings[1] = {Capability::Pan, 1, 2};
  draft.profile.fixedCount = 1;
  draft.profile.fixedChannels[0] = {3, 40};
  for (const uint32_t id : {1U, 2U}) controller->deleteFixture(id);
  uint32_t light = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(light, 0, draft) == EditResult::Ok);
  const uint32_t slow = addSwitch("Slow", {{light, 0, 100}, {light, 2, 9}, {light, 4, 255}});
  const uint32_t fast = addSwitch("Fast", {{light, 0, 200}, {light, 3, 0}});
  uint32_t now = 0;
  const auto check = [&now](std::array<uint8_t, 5> expected) {
    const Universe& universe = controller->renderFrame(now += 25);
    for (size_t i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_UINT8(expected[i], universe.get(i));
  };
  check({0, 128, 0, 40, 0});  // closed without a scene
  controller->operateSwitch(fast, SwitchAction::On);
  check({200, 128, 0, 0, 0});
  controller->operateSwitch(slow, SwitchAction::On);  // the last one counts
  check({100, 128, 9, 0, 255});
  controller->operateSwitch(fast, SwitchAction::Off);
  controller->operateSwitch(fast, SwitchAction::On);
  check({200, 128, 9, 0, 255});

  // Changes work at once, also with another address.
  uint32_t id = fast;
  TEST_ASSERT_TRUE(saveSwitch(id, 1, "Fast", SwitchMode::Toggle, {{light, 0, 201}}) ==
                   EditResult::Ok);
  check({201, 128, 9, 40, 255});
  draft.address = *DmxAddress::fromNumber(508);
  TEST_ASSERT_TRUE(controller->saveFixture(light, 1, draft) == EditResult::Ok);
  const Universe& universe = controller->renderFrame(now += 25);
  TEST_ASSERT_EQUAL_UINT8(0, universe.get(0));
  TEST_ASSERT_EQUAL_UINT8(201, universe.get(507));
  TEST_ASSERT_EQUAL_UINT8(255, universe.get(511));
}

static void test_switch_edits() {
  const uint32_t machine = addPlain(512);
  const uint32_t first = addSwitch("1", {{machine, 0, 1}});
  for (size_t i = 1; i < kMaxSwitches; ++i) addSwitch("More");
  constexpr SwitchMode kToggle = SwitchMode::Toggle;
  uint32_t id = 0;
  TEST_ASSERT_TRUE(saveSwitch(id, 0, "6", kToggle, {}) == EditResult::Full);
  id = 999;
  TEST_ASSERT_TRUE(saveSwitch(id, 1, "?", kToggle, {}) == EditResult::NotFound);
  id = first;
  TEST_ASSERT_TRUE(saveSwitch(id, 2, "1", kToggle, {}) == EditResult::Conflict);
  TEST_ASSERT_TRUE(saveSwitch(id, 1, "1", kToggle, {{machine, 1, 1}}) == EditResult::Invalid);
  TEST_ASSERT_TRUE(saveSwitch(id, 1, "1", kToggle, {{777, 0, 1}}) == EditResult::Invalid);

  controller->operateSwitch(first, SwitchAction::On);
  TEST_ASSERT_TRUE(saveSwitch(id, 1, "Fog", kToggle, {}) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->live().switchesOn.has(first));
  TEST_ASSERT_TRUE(saveSwitch(id, 2, "Fog", SwitchMode::Momentary, {}) == EditResult::Ok);
  TEST_ASSERT_FALSE(controller->live().switchesOn.has(first));
  TEST_ASSERT_EQUAL_UINT32(3, controller->show().switches[0].revision);

  storage.writesUntilFailure = 0;
  TEST_ASSERT_TRUE(saveSwitch(id, 3, "Fog", kToggle, {}) == EditResult::StorageFailed);
  TEST_ASSERT_TRUE(controller->deleteSwitch(id) == EditResult::StorageFailed);
  TEST_ASSERT_EQUAL_size_t(kMaxSwitches, controller->show().switchCount);
}

// The storage test in test/storage relies on this size.
static void test_largest_switch_fits() {
  const uint32_t machine = addPlain(400, kMaxSwitchChannels);
  ShowSwitch draft;
  TEST_ASSERT_TRUE(draft.name.set(std::string(32, '"')));
  draft.mode = SwitchMode::Momentary;
  for (uint16_t i = 0; i < kMaxSwitchChannels; ++i) TEST_ASSERT_TRUE(draft.add({machine, i, 255}));
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveSwitch(id, 0, draft) == EditResult::Ok);
  // The ids and channels can have more digits than here.
  const size_t size = storage.documents[{StorageKind::Switch, id}].size();
  TEST_ASSERT_LESS_THAN_size_t(2000, size + kMaxSwitchChannels * (8 + 1) + 16);
  controller->operateSwitch(id, SwitchAction::On);
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_UINT8(kMaxSwitchChannels, controller->show().switches[0].channelCount);
}

static void test_deleted_switch_has_no_effect() {
  const uint32_t machine = addPlain(511, 2);
  const uint32_t fog = addSwitch("Fog", {{machine, 0, 99}});
  const uint32_t strobe = addSwitch("Strobe", {{machine, 1, 98}});
  for (const uint32_t id : {fog, strobe}) controller->operateSwitch(id, SwitchAction::On);
  TEST_ASSERT_EQUAL_UINT8(99, controller->renderFrame(0).get(510));
  TEST_ASSERT_TRUE(controller->deleteSwitch(fog) == EditResult::Ok);
  TEST_ASSERT_TRUE(controller->deleteSwitch(fog) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->operateSwitch(fog, SwitchAction::On) == EditResult::NotFound);
  TEST_ASSERT_TRUE(controller->live().switchesOn.has(strobe));
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(25).get(510));
  TEST_ASSERT_EQUAL_UINT8(98, controller->renderFrame(50).get(511));
  TEST_ASSERT_TRUE(controller->deleteSwitch(strobe) == EditResult::Ok);
  controller->saveLiveState(0, true);
  restart();
  TEST_ASSERT_EQUAL_size_t(0, controller->show().switchCount);
  TEST_ASSERT_EQUAL_UINT32(strobe + 1, addSwitch("Next"));  // no id is used again
}

static void test_deleted_fixture_leaves_all_switches() {
  const uint32_t machine = addPlain(511);
  const uint32_t other = addPlain(512);
  addSwitch("Both", {{machine, 0, 1}, {other, 0, 2}});
  addSwitch("Other", {{other, 0, 3}});
  storage.writesUntilFailure = 0;
  TEST_ASSERT_TRUE(controller->deleteFixture(machine) == EditResult::StorageFailed);
  TEST_ASSERT_EQUAL_UINT8(2, controller->show().switches[0].channelCount);
  storage.writesUntilFailure = 100;
  const uint32_t revision = controller->live().revisions.switches;
  TEST_ASSERT_TRUE(controller->deleteFixture(machine) == EditResult::Ok);
  TEST_ASSERT_EQUAL_UINT32(revision + 1, controller->live().revisions.switches);
  for (int round = 0; round < 2; ++round) {
    const Show& show = controller->show();
    TEST_ASSERT_EQUAL_UINT8(1, show.switches[0].channelCount);
    TEST_ASSERT_EQUAL_UINT32(other, show.switches[0].channels[0].fixtureId);
    TEST_ASSERT_EQUAL_UINT32(2, show.switches[0].revision);
    TEST_ASSERT_EQUAL_UINT32(1, show.switches[1].revision);
    restart();
    TEST_ASSERT_TRUE(storage.broken.empty());
  }
  // The fixture got lost, but the switch still works for the others.
  storage.fixture(other) = "?";
  restart();
  TEST_ASSERT_EQUAL_size_t(1, storage.broken.size());
  TEST_ASSERT_EQUAL_size_t(2, controller->show().switchCount);
  TEST_ASSERT_EQUAL_UINT8(0, controller->show().switches[0].channelCount);
}

// The switch must not reach the next fixture.
static void test_switch_ignores_channels_that_a_fixture_has_lost() {
  uint32_t machine = addPlain(400, 2);
  const uint32_t fog = addSwitch("Fog", {{machine, 0, 7}, {machine, 1, 8}});
  controller->operateSwitch(fog, SwitchAction::On);
  TEST_ASSERT_EQUAL_UINT8(8, controller->renderFrame(0).get(400));
  TEST_ASSERT_TRUE(controller->saveFixture(machine, 1, plainAt(400, 1)) == EditResult::Ok);
  addPlain(401);
  TEST_ASSERT_EQUAL_UINT8(7, controller->renderFrame(25).get(399));
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(50).get(400));
  restart();
  TEST_ASSERT_TRUE(storage.broken.empty());
  TEST_ASSERT_EQUAL_size_t(1, controller->show().switchCount);
}

// A momentary switch must not stay on after a lost connection.
static void test_momentary_switch_goes_off() {
  const uint32_t id = addSwitch("Fog", {}, SwitchMode::Momentary);
  const auto isOn = [&] { return controller->live().switchesOn.has(id); };
  uint32_t now = 0U - 1000U;  // the clock overflows in between
  controller->renderFrame(now);
  controller->operateSwitch(id, SwitchAction::On);
  controller->renderFrame(now += 100);
  controller->renderFrame(now += Controller::kHoldMs - 1);
  TEST_ASSERT_TRUE(isOn());
  controller->operateSwitch(id, SwitchAction::Hold);
  controller->renderFrame(now += 25);
  controller->renderFrame(now += Controller::kHoldMs - 1);
  TEST_ASSERT_TRUE(isOn());
  const uint32_t revision = controller->live().revisions.any;
  controller->renderFrame(now += 1);
  TEST_ASSERT_FALSE(isOn());
  TEST_ASSERT_EQUAL_UINT32(revision + 1, controller->live().revisions.any);
  // A late message does not turn it on again.
  controller->operateSwitch(id, SwitchAction::Hold);
  controller->renderFrame(now += 25);
  TEST_ASSERT_FALSE(isOn());

  controller->operateSwitch(id, SwitchAction::On);
  controller->renderFrame(now += 25);
  controller->operateSwitch(id, SwitchAction::Off);
  TEST_ASSERT_FALSE(isOn());

  const uint32_t toggle = addSwitch("Toggle");
  controller->operateSwitch(toggle, SwitchAction::On);
  controller->renderFrame(now += 25);
  controller->renderFrame(now += 100000);
  TEST_ASSERT_TRUE(controller->live().switchesOn.has(toggle));
}

static void test_blackout_suppresses_switches() {
  const uint32_t fog = addSwitch("Fog", {{addPlain(512), 0, 200}});
  controller->operateSwitch(fog, SwitchAction::On);
  LiveChange change;
  change.blackout = true;
  controller->change(change);
  TEST_ASSERT_EQUAL_UINT8(0, controller->renderFrame(0).get(511));
  TEST_ASSERT_TRUE(controller->live().switchesOn.has(fog));
  change.blackout = false;
  change.master = 0.0F;  // only dims the light
  controller->change(change);
  TEST_ASSERT_EQUAL_UINT8(200, controller->renderFrame(25).get(511));
}

// Scenes and groups have nothing to control in it.
static void test_fixture_without_functions_leaves_scenes_and_groups() {
  useSingleFixtures(1);
  uint32_t id = 1;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 1, plainAt(1)) == EditResult::Ok);
  for (int round = 0; round < 2; ++round) {
    TEST_ASSERT_EQUAL_UINT8(3, controller->show().scenes[0].targetCount);
    TEST_ASSERT_EQUAL_UINT8(1, controller->show().groups[0].fixtureCount);
    restart();
    TEST_ASSERT_TRUE(storage.broken.empty());
  }
  JsonDocument document;
  FixtureGroup group;
  JsonProblem problem;
  TEST_ASSERT_TRUE(document.parse(R"({"name":"All","fixtures":[2,1]})") == JsonError::None);
  TEST_ASSERT_FALSE(readGroup(document.root(), controller->show(), false, group, problem));
  TEST_ASSERT_TRUE(problem.code == "unknown_fixture");
  TEST_ASSERT_TRUE(readGroup(document.root(), controller->show(), true, group, problem));
  TEST_ASSERT_EQUAL_UINT8(1, group.fixtureCount);
}

static void test_rejects_invalid_switches() {
  const auto readsSwitch = [](const std::string& text, bool skipUnknown = false) {
    JsonDocument document;
    ShowSwitch entry;
    JsonProblem problem;
    return document.parse(text) == JsonError::None &&
           readSwitch(document.root(), controller->show(), skipUnknown, entry, problem);
  };
  const std::string channel = R"({"fixture":1,"channel":2,"value":3})";
  const std::string good = R"({"name":"Fog","mode":"momentary","channels":[)" + channel + "]}";
  TEST_ASSERT_TRUE(readsSwitch(good));
  for (size_t length = 0; length < good.size(); ++length) {
    TEST_ASSERT_FALSE(readsSwitch(good.substr(0, length)));
  }
  for (const auto& [from, to] : std::initializer_list<std::pair<const char*, const char*>>{
           {"\"Fog\"", "\"\""}, {"\"name\"", "\"other\""}, {"\"momentary\"", "\"Toggle\""},
           {"\"momentary\"", "0"}, {"\"momentary\"", "\"a mode that is far too long\""},
           {"\"mode\"", "\"on\""}, {"\"channels\":[", "\"channels\":[1,"}}) {
    TEST_ASSERT_FALSE_MESSAGE(readsSwitch(replaced(good, from, to)), to);
  }
  TEST_ASSERT_FALSE(readsSwitch(replaced(good, "[" + channel + "]", "{}")));
  TEST_ASSERT_TRUE(readsSwitch(replaced(good, channel, "")));
  for (const char* bad :
       {"null", "{}", R"({"fixture":1,"channel":0,"value":3})",
        R"({"fixture":1,"channel":513,"value":3})", R"({"fixture":1,"channel":2,"value":256})",
        R"({"fixture":1,"channel":2,"value":-1})", R"({"fixture":"1","channel":2,"value":3})",
        R"({"fixture":1,"channel":2})", R"({"fixture":1,"channel":2,"value":3,"off":1})",
        R"({"fixture":1,"channel":2,"value":3},{"fixture":1,"channel":2,"value":4})"}) {
    TEST_ASSERT_FALSE_MESSAGE(readsSwitch(replaced(good, channel, bad)), bad);
  }
  const std::string unknown = replaced(good, "\"fixture\":1", "\"fixture\":77");
  TEST_ASSERT_FALSE(readsSwitch(unknown));
  TEST_ASSERT_TRUE(readsSwitch(unknown, true));
  std::string many;
  for (size_t i = 1; i <= kMaxSwitchChannels; ++i) {
    many += R"({"fixture":1,"channel":)" + std::to_string(i) + R"(,"value":3},)";
  }
  TEST_ASSERT_FALSE(readsSwitch(replaced(good, channel, many + R"({"fixture":2,"channel":1,"value":3})")));
  TEST_ASSERT_TRUE(readsSwitch(replaced(good, channel, many.substr(0, many.size() - 1))));

  // Not the id of a section.
  FixtureDraft bar = barAt(400, 2);
  uint32_t id = 0;
  TEST_ASSERT_TRUE(controller->saveFixture(id, 0, bar) == EditResult::Ok);
  TEST_ASSERT_TRUE(readsSwitch(replaced(good, "\"fixture\":1", "\"fixture\":" + std::to_string(id))));
  TEST_ASSERT_FALSE(
      readsSwitch(replaced(good, "\"fixture\":1", "\"fixture\":" + std::to_string(id + 1))));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_first_start_saves_the_sample_show);
  RUN_TEST(test_largest_scene_fits_and_survives_a_round_trip);
  RUN_TEST(test_every_16_bit_value_survives);
  RUN_TEST(test_rejects_invalid_fixtures);
  RUN_TEST(test_motion_range_survives_a_restart);
  RUN_TEST(test_filters_survive_a_restart);
  RUN_TEST(test_beam_survives_a_restart);
  RUN_TEST(test_usual_beam_values);
  RUN_TEST(test_dimmer_range_survives_a_restart);
  RUN_TEST(test_fixed_channels_survive_a_restart);
  RUN_TEST(test_largest_fixture_fits);
  RUN_TEST(test_sections_survive_a_restart);
  RUN_TEST(test_number_of_sections_can_change);
  RUN_TEST(test_rejects_invalid_scenes);
  RUN_TEST(test_truncated_scenes_are_rejected);
  RUN_TEST(test_beam_of_a_scene_survives);
  RUN_TEST(test_beam_effects_survive_a_restart);
  RUN_TEST(test_largest_scene_for_the_beam_fits);
  RUN_TEST(test_gobo_names_survive_a_restart);
  RUN_TEST(test_scenes_refer_to_gobos_by_name);
  RUN_TEST(test_too_large_scenes_are_rejected);
  RUN_TEST(test_rejects_invalid_settings);
  RUN_TEST(test_fixture_edits);
  RUN_TEST(test_deleted_fixture_leaves_all_scenes);
  RUN_TEST(test_scene_edits);
  RUN_TEST(test_copy_name_is_not_cut_inside_a_character);
  RUN_TEST(test_deleting_scenes_while_they_play);
  RUN_TEST(test_edited_scene_takes_its_new_layers);
  RUN_TEST(test_settings_are_saved);
  RUN_TEST(test_live_state_is_restored);
  RUN_TEST(test_damaged_layers);
  RUN_TEST(test_gobo_moves_from_the_color_to_the_beam);
  RUN_TEST(test_ids_are_not_reused);
  RUN_TEST(test_damaged_documents_are_set_aside);
  RUN_TEST(test_failing_storage_changes_nothing);
  RUN_TEST(test_unreadable_storage_is_not_touched);
  RUN_TEST(test_newer_format_is_not_touched);
  RUN_TEST(test_older_format_is_not_touched);
  RUN_TEST(test_format_4_is_still_read);
  RUN_TEST(test_movements_from_format_9_get_the_usual_place);
  RUN_TEST(test_interrupted_first_start_is_completed);
  RUN_TEST(test_show_without_settings_is_not_replaced);
  RUN_TEST(test_live_state_waits_until_nobody_operates);
  RUN_TEST(test_quiet_policy_saves_scenes_that_were_chosen);
  RUN_TEST(test_quiet_policy_does_not_reuse_ids);
  RUN_TEST(test_group_keeps_the_order_of_its_fixtures);
  RUN_TEST(test_groups_survive_a_restart);
  RUN_TEST(test_group_edits);
  RUN_TEST(test_deleted_fixture_leaves_all_groups);
  RUN_TEST(test_failing_storage_does_not_change_groups);
  RUN_TEST(test_damaged_groups_are_set_aside);
  RUN_TEST(test_show_with_groups_is_not_replaced);
  RUN_TEST(test_deleted_group_leaves_all_scenes);
  RUN_TEST(test_new_member_joins_the_running_scenes);
  RUN_TEST(test_largest_group_fits);
  RUN_TEST(test_audio_source_replaces_the_simulation);
  RUN_TEST(test_frame_shows_the_tempo_of_the_light);
  RUN_TEST(test_audio_source_is_saved);
  RUN_TEST(test_live_state_without_audio_source_is_valid);
  RUN_TEST(test_automation_is_saved);
  RUN_TEST(test_quiet_policy_does_not_save_the_automation);
  RUN_TEST(test_switches_survive_a_restart_but_go_off);
  RUN_TEST(test_switch_edits);
  RUN_TEST(test_switch_channels_and_order);
  RUN_TEST(test_switch_replaces_the_function_of_a_channel);
  RUN_TEST(test_largest_switch_fits);
  RUN_TEST(test_deleted_switch_has_no_effect);
  RUN_TEST(test_deleted_fixture_leaves_all_switches);
  RUN_TEST(test_switch_ignores_channels_that_a_fixture_has_lost);
  RUN_TEST(test_momentary_switch_goes_off);
  RUN_TEST(test_blackout_suppresses_switches);
  RUN_TEST(test_fixture_without_functions_leaves_scenes_and_groups);
  RUN_TEST(test_rejects_invalid_switches);
  return UNITY_END();
}

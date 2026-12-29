// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <memory>
#include <string>

#include "uniglow/layers.h"

using namespace uniglow;

static std::unique_ptr<Show> show;
static LayerTable layers;

static void setProfile(FixtureProfile& profile, std::initializer_list<Capability> capabilities) {
  profile = FixtureProfile();
  for (const Capability c : capabilities) {
    profile.mappings[profile.mappingCount++] = {c, profile.footprint++};
  }
}

static size_t addScene(std::initializer_list<ScenePart> parts,
                       std::initializer_list<uint32_t> groups) {
  const size_t index = show->sceneCount++;
  show->sceneInfo[index] = {static_cast<uint32_t>(index + 1), 1};
  Scene& scene = show->scenes[index];
  for (const ScenePart part : parts) scene.control(part);
  for (const uint32_t group : groups) {
    scene.targets[scene.targetCount].isGroup = true;
    scene.targets[scene.targetCount++].id = group;
  }
  return index;
}

// Fixtures 0 and 1 are spots in group 1, fixtures 2 and 3 are heads in group 2.
enum : size_t { kRed, kBlue, kFull, kCircle, kFinale };

void setUp() {
  show = std::make_unique<Show>();
  layers = LayerTable();
  FixtureProfile spot;
  FixtureProfile head;
  setProfile(spot, {Capability::Red});
  setProfile(head, {Capability::Red, Capability::Pan});
  for (uint32_t i = 0; i < 4; ++i) {
    show->patch.add(i < 2 ? spot : head, *DmxAddress::fromNumber(1 + 2 * i));
    show->fixtures[i].id = i + 11;
    show->groups[i / 2].add(i);
  }
  show->groupCount = 2;
  show->groupInfo[0].id = 1;
  show->groupInfo[1].id = 2;
  addScene({ScenePart::Color}, {1, 2});
  addScene({ScenePart::Color}, {1, 2});
  addScene({ScenePart::Brightness}, {1, 2});
  addScene({ScenePart::Movement}, {1, 2});
  addScene({ScenePart::Color, ScenePart::Brightness, ScenePart::Movement}, {2});
}
void tearDown() {}

// The ids for one part, for example "1 1 - x".
static std::string row(ScenePart part) {
  std::string text;
  for (size_t i = 0; i < 4; ++i) {
    const uint32_t id = layers.get(i, part);
    if (i > 0) text += ' ';
    text += id == LayerTable::kNone ? "-" : id == LayerTable::kOff ? "x" : std::to_string(id);
  }
  return text;
}

static void expectRows(const char* color, const char* brightness, const char* movement) {
  TEST_ASSERT_EQUAL_STRING(color, row(ScenePart::Color).c_str());
  TEST_ASSERT_EQUAL_STRING(brightness, row(ScenePart::Brightness).c_str());
  TEST_ASSERT_EQUAL_STRING(movement, row(ScenePart::Movement).c_str());
}

static void test_scenes_only_take_their_own_layers() {
  startScene(layers, *show, kRed);
  startScene(layers, *show, kCircle);  // spots cannot move
  expectRows("1 1 1 1", "- - - -", "- - 4 4");
  startScene(layers, *show, kFinale);
  expectRows("1 1 5 5", "- - 5 5", "- - 5 5");
  startScene(layers, *show, kBlue, 0);  // only in one group
  expectRows("2 2 5 5", "- - 5 5", "- - 5 5");
  startScene(layers, *show, kFinale, 0);  // does not control anything there
  startScene(layers, *show, 99);
  startScene(layers, *show, kBlue, 99);
  expectRows("2 2 5 5", "- - 5 5", "- - 5 5");
}

static void test_clearing_a_part() {
  startScene(layers, *show, kRed);
  startScene(layers, *show, kFull);
  startScene(layers, *show, kCircle);
  clearPart(layers, *show, ScenePart::Brightness, 1);
  expectRows("1 1 1 1", "3 3 x x", "- - 4 4");
  clearPart(layers, *show, ScenePart::Movement);
  clearPart(layers, *show, ScenePart::Color, 0);
  expectRows("- - 1 1", "3 3 x x", "- - - -");
}

static void test_completeness() {
  TEST_ASSERT_FALSE(isComplete(layers, *show, kRed));
  startScene(layers, *show, kRed);
  TEST_ASSERT_TRUE(isComplete(layers, *show, kRed));
  startScene(layers, *show, kBlue, 1);
  TEST_ASSERT_FALSE(isComplete(layers, *show, kRed));
  TEST_ASSERT_FALSE(isComplete(layers, *show, kBlue));
  show->scenes[kRed].targetCount = 0;
  TEST_ASSERT_FALSE(isComplete(layers, *show, kRed));
  TEST_ASSERT_FALSE(isComplete(layers, *show, 99));
}

static void test_first_scenes_do_not_overlap() {
  startFirstScenes(layers, *show);
  expectRows("1 1 1 1", "3 3 3 3", "- - 4 4");
  layers = LayerTable();
  std::swap(show->scenes[kRed], show->scenes[kFinale]);
  startFirstScenes(layers, *show);  // the others would overlap
  expectRows("- - 1 1", "- - 1 1", "- - 1 1");
}

static void test_cleaning_only_removes_what_is_gone() {
  startScene(layers, *show, kFinale);
  startScene(layers, *show, kRed, 0);
  clearPart(layers, *show, ScenePart::Brightness, 0);
  cleanLayers(layers, *show);
  expectRows("1 1 5 5", "x x 5 5", "- - 5 5");
  show->scenes[kFinale].control(ScenePart::Color, false);
  show->groups[1].remove(3);
  show->groups[0].remove(0);  // "off" stays, no matter which groups there are
  cleanLayers(layers, *show);
  expectRows("- 1 - -", "x x 5 -", "- - 5 -");
  show->patch.remove(1);
  show->sceneInfo[kFinale].id = 77;
  cleanLayers(layers, *show);
  expectRows("- - - -", "x - - -", "- - - -");
}

static void test_new_members_join_their_group() {
  startScene(layers, *show, kRed);
  startScene(layers, *show, kFull, 1);
  startScene(layers, *show, kFinale, 1);
  clearPart(layers, *show, ScenePart::Brightness, 0);
  show->groups[1].remove(3);
  const FixtureGroup before = show->groups[1];
  layers.fixtures[3] = {LayerTable::kNone, LayerTable::kNone, 4};  // keeps its movement
  layers.fixtures[0] = {LayerTable::kNone, LayerTable::kOff, LayerTable::kNone};
  show->groups[1].add(3);
  show->groups[1].add(0);
  joinGroup(layers, *show, 1, before);
  expectRows("5 1 5 5", "x x 5 5", "- - 5 4");
}

static void test_new_members_also_stay_dark() {
  startScene(layers, *show, kRed);
  clearPart(layers, *show, ScenePart::Brightness);
  FixtureGroup before = show->groups[0];
  before.remove(1);
  layers.fixtures[1] = {};
  joinGroup(layers, *show, 0, before);
  expectRows("1 1 1 1", "x x x x", "- - - -");
  // A scene for a single member does not concern the others.
  layers = LayerTable();
  show->scenes[kRed].targets[0] = SceneTarget();
  show->scenes[kRed].targets[0].id = 11;
  startScene(layers, *show, kRed, 0);
  joinGroup(layers, *show, 0, before);
  joinGroup(layers, *show, 99, before);
  expectRows("1 - - -", "- - - -", "- - - -");
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_scenes_only_take_their_own_layers);
  RUN_TEST(test_clearing_a_part);
  RUN_TEST(test_completeness);
  RUN_TEST(test_first_scenes_do_not_overlap);
  RUN_TEST(test_cleaning_only_removes_what_is_gone);
  RUN_TEST(test_new_members_join_their_group);
  RUN_TEST(test_new_members_also_stay_dark);
  return UNITY_END();
}

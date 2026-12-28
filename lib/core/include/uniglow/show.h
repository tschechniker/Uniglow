// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/engine.h"
#include "uniglow/fixtures.h"
#include "uniglow/name.h"
#include "uniglow/scenes.h"

namespace uniglow {

constexpr size_t kMaxScenes = 24;
constexpr size_t kMaxGroups = 16;

struct FixtureInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;  // grows with every change
  Name name;
};

struct SceneInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;
};

// Everything a user can edit. FixtureInfo has the same index as the fixture in
// the patch, SceneInfo the same as the scene.
// Fixtures that belong together, in an order chosen by the user. A fixture may
// be in several groups, and a group may be empty.
struct FixtureGroup {
  Name name;
  std::array<uint8_t, kMaxFixtures> fixtures{};  // indexes in the patch
  uint8_t fixtureCount = 0;

  bool contains(size_t fixture) const;
  // Appends a fixture. Returns false if it is already there or does not fit.
  bool add(size_t fixture);
  // Keeps the order of the others.
  void remove(size_t fixture);
};

struct GroupInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;
};

struct Show {
  Patch patch;
  std::array<FixtureInfo, kMaxFixtures> fixtures{};
  std::array<Scene, kMaxScenes> scenes{};
  std::array<SceneInfo, kMaxScenes> sceneInfo{};
  size_t sceneCount = 0;
  std::array<FixtureGroup, kMaxGroups> groups{};
  std::array<GroupInfo, kMaxGroups> groupInfo{};
  size_t groupCount = 0;
  EngineConfig config{};

  // Return the index, or kNotFound.
  static constexpr size_t kNotFound = static_cast<size_t>(-1);
  size_t findFixture(uint32_t id) const;
  size_t findScene(uint32_t id) const;
  size_t findGroup(uint32_t id) const;

  // Removes all fixtures, scenes and groups.
  void clear();
};

// A new or changed fixture.
struct FixtureDraft {
  Name name;
  DmxAddress address = *DmxAddress::fromNumber(1);
  FixtureProfile profile{};
};

// Two RGB spots, two moving heads and three scenes. The show must be empty.
void fillSampleShow(Show& show);

}  // namespace uniglow

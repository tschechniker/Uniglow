// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fixtures.h"
#include "uniglow/groups.h"
#include "uniglow/name.h"
#include "uniglow/reactions.h"
#include "uniglow/scenes.h"
#include "uniglow/switches.h"

namespace uniglow {

constexpr size_t kMaxScenes = 64;
constexpr size_t kMaxGroups = 16;

// Each section has an id of its own. The name and the revision are those of the
// whole fixture, whose id is the one of its first section.
struct FixtureInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;  // grows with every change
  Name name;
  Name section;  // may be empty
};

struct SceneInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;
};

struct GroupInfo {
  uint32_t id = 0;  // never reused
  uint32_t revision = 0;
};

// Everything a user can edit. FixtureInfo has the same index as the fixture in
// the patch, SceneInfo the same as the scene and GroupInfo the same as the group.
struct Show {
  Patch patch;
  std::array<FixtureInfo, kMaxFixtures> fixtures{};
  std::array<Scene, kMaxScenes> scenes{};
  std::array<SceneInfo, kMaxScenes> sceneInfo{};
  size_t sceneCount = 0;
  std::array<FixtureGroup, kMaxGroups> groups{};
  std::array<GroupInfo, kMaxGroups> groupInfo{};
  size_t groupCount = 0;
  std::array<ShowSwitch, kMaxSwitches> switches{};
  size_t switchCount = 0;
  EngineConfig config{};

  // Return the index, or kNotFound.
  static constexpr size_t kNotFound = static_cast<size_t>(-1);
  size_t findFixture(uint32_t id) const;
  size_t findScene(uint32_t id) const;
  size_t findGroup(uint32_t id) const;
  size_t findSwitch(uint32_t id) const;
  // Only fixtures that scenes and groups can use. Without any capability, there
  // is nothing to control.
  size_t findControllable(uint32_t id) const;

  // Removes all fixtures, scenes, groups and switches.
  void clear();
};

struct SectionInfo {
  uint32_t id = 0;
  Name name;  // may be empty
};
using SectionInfos = std::array<SectionInfo, kMaxSections>;

// A new or changed fixture. The ids only matter for a stored one.
struct FixtureDraft {
  Name name;
  SectionInfos sections{};
  DmxAddress address = *DmxAddress::fromNumber(1);
  FixtureProfile profile{};
};

// Two RGB spots and two moving heads in two groups, with three scenes each for
// color, brightness and movement. The show must be empty.
void fillSampleShow(Show& show);

}  // namespace uniglow

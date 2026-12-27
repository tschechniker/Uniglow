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
struct Show {
  Patch patch;
  std::array<FixtureInfo, kMaxFixtures> fixtures{};
  std::array<Scene, kMaxScenes> scenes{};
  std::array<SceneInfo, kMaxScenes> sceneInfo{};
  size_t sceneCount = 0;
  EngineConfig config{};

  // Return the index, or kNotFound.
  static constexpr size_t kNotFound = static_cast<size_t>(-1);
  size_t findFixture(uint32_t id) const;
  size_t findScene(uint32_t id) const;

  // Removes all fixtures and scenes.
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

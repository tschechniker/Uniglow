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
  Name name;
};

struct SceneInfo {
  uint32_t id = 0;  // never reused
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
};

// Two RGB spots, two moving heads and three scenes. The show must be empty.
void fillSampleShow(Show& show);

}  // namespace uniglow

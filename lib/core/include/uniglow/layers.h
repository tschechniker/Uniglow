// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/scenes.h"
#include "uniglow/show.h"

namespace uniglow {

// Which scene controls which part of each fixture. The scene that was started
// last wins, but only for its own fixtures and parts.
struct LayerTable {
  // No scene. Then the color is white, the movement is centered, the beam is in
  // its normal position, and a fixture lights up fully as soon as it has a color.
  static constexpr uint32_t kNone = 0;
  // Always dark, even with a color. Only for the brightness.
  static constexpr uint32_t kOff = 0xFFFFFFFFU;

  using Row = std::array<uint32_t, kScenePartCount>;  // ids of scenes
  std::array<Row, kMaxFixtures> fixtures{};           // same index as in the patch

  uint32_t get(size_t fixture, ScenePart part) const {
    return fixtures[fixture][static_cast<size_t>(part)];
  }
  void set(size_t fixture, ScenePart part, uint32_t scene) {
    fixtures[fixture][static_cast<size_t>(part)] = scene;
  }
};

// All functions take indexes in the show. With a group, they only affect the
// fixtures in it.
constexpr size_t kAllGroups = Show::kNotFound;

// Gives the scene all layers that it controls.
void startScene(LayerTable& layers, const Show& show, size_t scene, size_t group = kAllGroups);

// Layers that are already part of a new look.
using LayerSet = std::array<std::array<bool, kScenePartCount>, kMaxFixtures>;

// Starts a scene and marks its layers as taken. Changes nothing and returns
// false if one of them was taken before, or if none is left. Leaves fixtures
// alone whose brightness is off.
bool addToLook(LayerTable& layers, LayerSet& taken, const Show& show, size_t scene);

// Takes the layers away from all scenes. The brightness is then off.
void clearPart(LayerTable& layers, const Show& show, ScenePart part, size_t group = kAllGroups);

// Starts the first scenes that do not get in each other's way.
void startFirstScenes(LayerTable& layers, const Show& show);

// True if the scene has all the layers that it controls, and at least one.
bool isComplete(const LayerTable& layers, const Show& show, size_t scene);

// Removes scenes from layers that they no longer control, for example because
// they were edited or deleted.
void cleanLayers(LayerTable& layers, const Show& show);

// Fixtures that were added to a group show what the others in the group do,
// as far as they do not show anything yet. before is the group without them.
void joinGroup(LayerTable& layers, const Show& show, size_t group, const FixtureGroup& before);

}  // namespace uniglow

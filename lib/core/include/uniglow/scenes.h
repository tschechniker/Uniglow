// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/effects.h"
#include "uniglow/fixtures.h"
#include "uniglow/name.h"

namespace uniglow {

constexpr size_t kMaxSceneEffects = 8;  // per scene and effect type
constexpr size_t kMaxSceneTargets = 64;

// A scene controls one or more parts of its fixtures. Different scenes can
// control the parts of the same fixture at the same time.
enum class ScenePart : uint8_t {
  Color,       // all emitters, the color wheel and the gobo
  Brightness,  // dimmer and shutter
  Movement,    // pan and tilt
};
constexpr size_t kScenePartCount = 3;
using PartSet = std::array<bool, kScenePartCount>;

ScenePart partOf(Capability capability);

// True if the part makes a difference for this fixture. Without a dimmer
// channel, the emitters take over its task.
bool suits(CapabilitySet capabilities, ScenePart part);

// What a group or a single fixture does in a scene. The base values apply to
// everything that no effect controls, for example the dimmer or the gobo.
struct SceneTarget {
  static constexpr int8_t kNone = -1;

  bool isGroup = false;
  uint32_t id = 0;  // of the group or fixture
  FixtureState base{};
  int8_t gradient = kNone;  // index in Scene::gradients
  int8_t movement = kNone;  // index in Scene::movements
  int8_t dimmer = kNone;    // index in Scene::dimmers, scales the base dimmer
  // Shift within the cycle, in addition to the spread of the effect.
  uint32_t gradientOffset = 0;
  uint32_t movementOffset = 0;
  uint32_t dimmerOffset = 0;
};

// When the automation may choose a scene.
struct SceneAutomation {
  static constexpr uint16_t kMinBpm = 40;
  static constexpr uint16_t kMaxBpm = 240;

  bool enabled = false;
  uint16_t minBpm = 80;
  uint16_t maxBpm = 160;

  bool isValid() const { return minBpm >= kMinBpm && minBpm <= maxBpm && maxBpm <= kMaxBpm; }
  // How far a tempo is away from the range, 0 inside. Without a tempo, all fit.
  float distance(float bpm) const;
};

// Fixtures that use the same effect share its phase and stay in sync.
struct Scene {
  Name name;
  PartSet parts{};  // what the scene controls
  // The order of the fixtures in chases and spreads. A fixture that has its own
  // target ignores those of its groups. Otherwise the first group counts.
  std::array<SceneTarget, kMaxSceneTargets> targets{};
  std::array<ColorGradient, kMaxSceneEffects> gradients{};
  std::array<Movement, kMaxSceneEffects> movements{};
  std::array<DimmerEffect, kMaxSceneEffects> dimmers{};
  uint8_t targetCount = 0;
  uint8_t gradientCount = 0;
  uint8_t movementCount = 0;
  uint8_t dimmerCount = 0;
  uint32_t fadeMs = 2000;  // how long it takes to fade to this scene
  uint8_t fadeBeats = 0;   // not 0: fade for this many beats instead
  SceneAutomation automation{};

  bool controls(ScenePart part) const { return parts[static_cast<size_t>(part)]; }
  Scene& control(ScenePart part, bool enabled = true) {
    parts[static_cast<size_t>(part)] = enabled;
    return *this;
  }

  // True if the scene controls something, all counts and references are in
  // range and no target appears twice. Does not check whether targets exist.
  bool isValid() const;

  bool hasTarget(bool isGroup, uint32_t id) const;
  void removeTarget(bool isGroup, uint32_t id);
};

}  // namespace uniglow

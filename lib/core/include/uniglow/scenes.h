// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/beat.h"
#include "uniglow/effects.h"
#include "uniglow/fixtures.h"
#include "uniglow/name.h"

namespace uniglow {

constexpr size_t kMaxSceneEffects = 8;  // per scene and effect type

// What one fixture does in a scene. The base values apply to everything that
// no effect controls, for example the dimmer or the gobo.
struct FixtureAssignment {
  static constexpr int8_t kNone = -1;

  uint8_t fixture = 0;  // index in the patch
  FixtureState base{};
  int8_t gradient = kNone;  // index in Scene::gradients
  int8_t movement = kNone;  // index in Scene::movements
  int8_t dimmer = kNone;    // index in Scene::dimmers, scales the base dimmer
  // Shift within the cycle, so that fixtures can follow each other.
  uint32_t gradientOffset = 0;
  uint32_t movementOffset = 0;
  uint32_t dimmerOffset = 0;
};

// Fixtures that use the same effect share its phase and stay in sync.
struct Scene {
  Name name;
  std::array<FixtureAssignment, kMaxFixtures> assignments{};
  std::array<ColorGradient, kMaxSceneEffects> gradients{};
  std::array<Movement, kMaxSceneEffects> movements{};
  std::array<DimmerEffect, kMaxSceneEffects> dimmers{};
  uint8_t assignmentCount = 0;
  uint8_t gradientCount = 0;
  uint8_t movementCount = 0;
  uint8_t dimmerCount = 0;
  uint32_t fadeMs = 2000;  // how long it takes to fade to this scene
  uint8_t fadeBeats = 0;   // not 0: fade for this many beats instead

  // Which reaction rules may act while this scene is active. Effects that are
  // set to beats always follow the music.
  bool followsTempo = true;
  bool changesOnBeats = true;

  // True if all counts and references are in range and each fixture is
  // assigned at most once.
  bool isValid(size_t fixtureCount) const;
};

using FixtureStates = std::array<FixtureState, kMaxFixtures>;

// Runs the effects of one scene.
class ScenePlayer {
 public:
  // Copies the scene, so that the original may change while this one plays.
  void start(const Scene& scene, const BeatTime& time = {});
  // Changes the scene without restarting its effects.
  void replace(const Scene& scene, const BeatTime& time = {});
  // The speed only applies to effects that are not set to beats.
  void advance(uint32_t elapsedMs, float speed, float maxFlashHz, const BeatTime& time = {});
  // Fixtures without an assignment get the default state, which is dark.
  void render(FixtureStates& states) const;

  // The scene that was started last, or an empty one.
  const Scene& scene() const { return scene_; }

 private:
  // Finds out which effects act on the same fixture and the order of chases.
  void prepare();

  Scene scene_{};
  std::array<Phase, kMaxSceneEffects> gradientPhases_{};
  std::array<Phase, kMaxSceneEffects> movementPhases_{};
  std::array<Phase, kMaxSceneEffects> dimmerPhases_{};
  std::array<BeatCycle, kMaxSceneEffects> gradientBeats_{};
  std::array<BeatCycle, kMaxSceneEffects> movementBeats_{};
  std::array<BeatCycle, kMaxSceneEffects> dimmerBeats_{};
  // Color and brightness of a fixture may both flash. Then each effect gets
  // half of the flash limit, so that they stay below it together.
  std::array<bool, kMaxSceneEffects> gradientShares_{};
  std::array<bool, kMaxSceneEffects> dimmerShares_{};
  // The fixtures of a chase follow each other in the order of the patch.
  std::array<uint8_t, kMaxFixtures> dimmerPositions_{};  // for each assignment
  std::array<uint8_t, kMaxSceneEffects> dimmerFixtures_{};
};

// Crossfades between scenes. Continuous values fade, discrete ones switch in
// the middle. Both scenes keep running during the fade.
class SceneMixer {
 public:
  // Fades from whatever is visible right now, even during another fade.
  void start(const Scene& scene) { start(scene, scene.fadeMs, {}); }
  void start(const Scene& scene, uint32_t fadeMs, const BeatTime& time);
  // For a scene that was edited while it is active: its effects continue and
  // the difference fades in quickly.
  void replace(const Scene& scene, const BeatTime& time = {});
  void advance(uint32_t elapsedMs, float speed, float maxFlashHz, const BeatTime& time = {});

  const FixtureStates& states() const { return output_; }
  bool isFading() const { return elapsedMs_ < fadeMs_; }
  const Scene& scene() const { return current_.scene(); }

 private:
  static constexpr uint32_t kReplaceFadeMs = 300;

  void render();

  ScenePlayer current_;
  ScenePlayer previous_;
  bool hasScene_ = false;
  bool fromFrozen_ = false;  // fade from frozen_ instead of previous_
  uint32_t fadeMs_ = 0;
  uint32_t elapsedMs_ = 0;
  FixtureStates frozen_{};
  FixtureStates output_{};
  FixtureStates from_{};
};

}  // namespace uniglow

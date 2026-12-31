// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/beat.h"
#include "uniglow/scenes.h"
#include "uniglow/show.h"

namespace uniglow {

// The fixtures of a scene in their order, each with the target that applies.
struct SceneCast {
  struct Member {
    uint8_t fixture = 0;  // index in the patch
    uint8_t target = 0;   // index in Scene::targets
  };
  std::array<Member, kMaxFixtures> members{};
  uint8_t count = 0;
};

SceneCast castOf(const Show& show, const Scene& scene);

// What one fixture does while a scene runs. Offsets include the spread.
struct FixtureUse {
  FixtureState base{};
  int8_t gradient = SceneTarget::kNone;
  int8_t movement = SceneTarget::kNone;
  int8_t dimmer = SceneTarget::kNone;
  uint8_t chasePosition = 0;
  uint32_t gradientOffset = 0;
  uint32_t movementOffset = 0;
  uint32_t dimmerOffset = 0;
  MotionRange motion{};  // of the fixture, if it has a movement

  bool operator==(const FixtureUse& other) const;
};

// Has the same index as the patch. Fixtures that a scene does not control stay
// at the default, which is dark and centered.
struct SceneUses {
  std::array<FixtureUse, kMaxFixtures> fixtures{};
  std::array<uint8_t, kMaxSceneEffects> chaseLengths{};  // for each brightness effect

  // Only counts fixtures that an effect makes a difference for, so that chases
  // have no gaps. Sections count separately unless the effect is for whole
  // fixtures.
  void resolve(const Show& show, const Scene& scene);
  bool operator==(const SceneUses& other) const {
    return chaseLengths == other.chaseLengths && fixtures == other.fixtures;
  }
};

// How fast effects run that are not set to beats.
struct EffectSpeed {
  float base = 1.0F;
  float tempoFactor = 1.0F;  // only for effects that follow the tempo
};

// Runs the effects of one scene for all its fixtures, no matter how many of
// them show it. So a fixture that joins later is in sync with the others.
class ScenePlayer {
 public:
  // Copies everything, so that the show may change while the scene runs.
  void start(const SceneInfo& info, const Scene& scene, const SceneUses& uses,
             const BeatTime& time = {});
  // Changes the scene without restarting its effects.
  void replace(const SceneInfo& info, const Scene& scene, const SceneUses& uses,
               const BeatTime& time = {});
  void stop() { info_ = {}; }

  // The scene that is running, or an id of 0.
  const SceneInfo& info() const { return info_; }
  const SceneUses& uses() const { return uses_; }

  void advance(uint32_t elapsedMs, const EffectSpeed& speed, float maxFlashHz,
               const BeatTime& time = {});

  // Only sets the values that belong to the part.
  void render(size_t fixture, ScenePart part, FixtureState& state) const;

  // Color and brightness of a fixture may both flash, also if they come from
  // different scenes. Then each effect gets half of the flash limit, so that
  // they stay below it together.
  void clearShares();
  void shareGradient(size_t fixture);
  void shareDimmer(size_t fixture);
  bool changesColor(size_t fixture) const;
  bool changesBrightness(size_t fixture) const;

 private:
  SceneInfo info_{};
  SceneUses uses_{};
  std::array<ColorGradient, kMaxSceneEffects> gradients_{};
  std::array<Movement, kMaxSceneEffects> movements_{};
  std::array<DimmerEffect, kMaxSceneEffects> dimmers_{};
  uint8_t gradientCount_ = 0;
  uint8_t movementCount_ = 0;
  uint8_t dimmerCount_ = 0;
  std::array<Phase, kMaxSceneEffects> gradientPhases_{};
  std::array<Phase, kMaxSceneEffects> movementPhases_{};
  std::array<Phase, kMaxSceneEffects> dimmerPhases_{};
  std::array<BeatCycle, kMaxSceneEffects> gradientBeats_{};
  std::array<BeatCycle, kMaxSceneEffects> movementBeats_{};
  std::array<BeatCycle, kMaxSceneEffects> dimmerBeats_{};
  std::array<bool, kMaxSceneEffects> gradientShares_{};
  std::array<bool, kMaxSceneEffects> dimmerShares_{};
};

}  // namespace uniglow

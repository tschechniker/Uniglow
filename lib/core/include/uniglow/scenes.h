// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/beam_effect.h"
#include "uniglow/effects.h"
#include "uniglow/fixtures.h"
#include "uniglow/name.h"

namespace uniglow {

constexpr size_t kMaxSceneEffects = 8;  // per scene and effect type
constexpr size_t kMaxBeamEffects = 8;   // one for each function of the beam
constexpr size_t kMaxSceneTargets = 64;
constexpr size_t kMaxSceneGobos = 16;

// A scene controls one or more parts of its fixtures. Different scenes can
// control the parts of the same fixture at the same time.
enum class ScenePart : uint8_t {
  Color,       // all emitters, the color wheel and the color temperature
  Brightness,  // dimmer and shutter
  Movement,    // pan and tilt
  Beam,        // zoom, focus, iris, frost, gobo and prism
};
constexpr size_t kScenePartCount = 4;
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
  // The functions in base that the scene sets, as far as isOptional(). Without
  // that, a fixture uses its own normal position.
  CapabilitySet chosen{};
  int8_t gradient = kNone;  // index in Scene::gradients
  int8_t movement = kNone;  // index in Scene::movements
  int8_t dimmer = kNone;    // index in Scene::dimmers, scales the base dimmer
  // Index in Scene::gobos, replaces the one in base. Each fixture uses its own
  // value for this name, or none if it does not have such a gobo.
  int8_t gobo = kNone;
  // Shift within the cycle, in addition to the spread of the effect.
  uint32_t gradientOffset = 0;
  uint32_t movementOffset = 0;
  uint32_t dimmerOffset = 0;

  // The gobo and the functions that shape the beam.
  static constexpr bool isOptional(Capability capability) {
    return isBeam(capability) || capability == Capability::Gobo;
  }
  SceneTarget& choose(Capability capability, uint16_t value) {
    base.set(capability, value);
    chosen.add(capability);
    if (capability == Capability::Gobo) gobo = kNone;
    return *this;
  }
};

// How powerful the music feels.
enum class EnergyLevel : uint8_t { Calm, Normal, Strong };
constexpr size_t kEnergyLevelCount = 3;
using EnergySet = std::array<bool, kEnergyLevelCount>;

// When the automation may choose a scene.
struct SceneAutomation {
  bool enabled = false;
  EnergySet energy{true, true, true};  // the music that the scene fits

  // At least one level.
  bool isValid() const;
  // How many levels the closest one is away, 0 if the scene fits.
  uint8_t distance(EnergyLevel level) const;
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
  // At most one for each function. They apply to all targets and replace the base
  // value of their function. Fixtures without the function ignore them.
  std::array<BeamEffect, kMaxBeamEffects> beams{};
  std::array<Name, kMaxSceneGobos> gobos{};  // the names that targets and effects use
  uint8_t targetCount = 0;
  uint8_t gradientCount = 0;
  uint8_t movementCount = 0;
  uint8_t dimmerCount = 0;
  uint8_t beamCount = 0;
  uint8_t goboCount = 0;
  uint32_t fadeMs = 2000;  // how long it takes to fade to this scene
  uint8_t fadeBeats = 0;   // not 0: fade for this many beats instead
  SceneAutomation automation{};

  bool controls(ScenePart part) const { return parts[static_cast<size_t>(part)]; }
  Scene& control(ScenePart part, bool enabled = true) {
    parts[static_cast<size_t>(part)] = enabled;
    return *this;
  }

  // Chooses a gobo by its name for this target of the scene. Returns false if the
  // scene already uses too many names.
  bool chooseGobo(SceneTarget& target, const Name& wanted);
  // The same for the next step of an effect, which also has a limit.
  bool addGobo(BeamEffect& effect, const Name& wanted);

  // True if the scene controls something, all counts and references are in
  // range and no target appears twice. Does not check whether targets exist.
  bool isValid() const;

  bool hasTarget(bool isGroup, uint32_t id) const;
  void removeTarget(bool isGroup, uint32_t id);

 private:
  // The index of a name, which is added if it is new, or SceneTarget::kNone.
  int8_t findGobo(const Name& wanted);
};

}  // namespace uniglow

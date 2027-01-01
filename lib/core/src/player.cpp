// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/player.h"

#include <algorithm>
#include <limits>

namespace uniglow {

namespace {

constexpr int8_t kNone = SceneTarget::kNone;

// Where a section is in the order of its effects.
struct Places {
  int8_t gradient = kNone;
  int8_t movement = kNone;
  int8_t dimmer = kNone;
  uint8_t gradientPosition = 0;
  uint8_t movementPosition = 0;
  uint8_t dimmerPosition = 0;
};

Phase phaseOf(const BeatCycle& cycle, float direction) {
  return Phase(direction < 0.0F ? 0U - cycle.value() : cycle.value());
}

float speedOf(const EffectSpeed& speed, bool followsTempo) {
  return followsTempo ? speed.base * speed.tempoFactor : speed.base;
}

}  // namespace

SceneCast castOf(const Show& show, const Scene& scene) {
  constexpr uint8_t kFree = 0xFF;
  std::array<uint8_t, kMaxFixtures> owners;
  owners.fill(kFree);
  for (uint8_t i = 0; i < scene.targetCount; ++i) {
    if (scene.targets[i].isGroup) continue;
    const size_t fixture = show.findFixture(scene.targets[i].id);
    if (fixture != Show::kNotFound) owners[fixture] = i;
  }
  SceneCast cast;
  const auto add = [&](size_t fixture, uint8_t target) {
    cast.members[cast.count++] = {static_cast<uint8_t>(fixture), target};
  };
  for (uint8_t i = 0; i < scene.targetCount; ++i) {
    if (!scene.targets[i].isGroup) {
      const size_t fixture = show.findFixture(scene.targets[i].id);
      if (fixture != Show::kNotFound && owners[fixture] == i) add(fixture, i);
      continue;
    }
    const size_t index = show.findGroup(scene.targets[i].id);
    if (index == Show::kNotFound) continue;
    const FixtureGroup& group = show.groups[index];
    for (size_t k = 0; k < group.fixtureCount; ++k) {
      const size_t fixture = group.fixtures[k];
      if (!show.patch.has(fixture) || owners[fixture] != kFree) continue;
      owners[fixture] = i;
      add(fixture, i);
    }
  }
  return cast;
}

bool FixtureUse::operator==(const FixtureUse& other) const {
  return base == other.base && gradient == other.gradient && movement == other.movement &&
         dimmer == other.dimmer && chasePosition == other.chasePosition &&
         gradientOffset == other.gradientOffset && movementOffset == other.movementOffset &&
         dimmerOffset == other.dimmerOffset && motion == other.motion;
}

void SceneUses::resolve(const Show& show, const Scene& scene) {
  using Counts = std::array<uint8_t, kMaxSceneEffects>;
  fixtures.fill(FixtureUse());
  Counts gradients{};
  Counts movements{};
  Counts dimmers{};
  const SceneCast cast = castOf(show, scene);
  const Patch& patch = show.patch;
  // The first round counts the fixtures of each effect, the second one uses it.
  for (const bool isCounting : {true, false}) {
    Counts gradientPositions{};
    Counts movementPositions{};
    Counts dimmerPositions{};
    std::array<Places, kMaxFixtures> places{};
    // Returns the place among all that use this effect.
    const auto place = [&](size_t section, int8_t Places::*type, int8_t effect, bool wholeFixtures,
                           Counts& positions, uint8_t Places::*position) {
      uint8_t result = 0;
      bool isKnown = false;
      if (wholeFixtures) {
        for (size_t k = 0; k < patch.profile(section).sectionCount && !isKnown; ++k) {
          const Places& other = places[patch.section(section, k)];
          if (other.*type != effect) continue;
          isKnown = true;
          result = other.*position;
        }
      }
      if (!isKnown) result = positions[static_cast<size_t>(effect)]++;
      places[section].*type = effect;
      places[section].*position = result;
      return result;
    };
    for (size_t i = 0; i < cast.count; ++i) {
      const size_t fixture = cast.members[i].fixture;
      const SceneTarget& target = scene.targets[cast.members[i].target];
      const auto isUsed = [&](ScenePart part, int8_t effect) {
        return effect != kNone && scene.controls(part) && suits(patch.capabilities(fixture), part);
      };
      FixtureUse& use = fixtures[fixture];
      use.base = target.base;
      for (size_t k = 0; k < kCapabilityCount; ++k) {
        const auto capability = static_cast<Capability>(k);
        if (!hasOwnRest(capability) || target.chosen.has(capability)) continue;
        use.base.set(capability, patch.profile(fixture).beam[capability].rest);
      }
      if (target.gobo != kNone) {
        const Name& name = scene.gobos[static_cast<size_t>(target.gobo)];
        const Gobo* gobo = patch.profile(fixture).findGobo(name.view());
        use.base.set(Capability::Gobo, gobo ? gobo->value : 0);
      }
      if (isUsed(ScenePart::Color, target.gradient)) {
        const auto effect = static_cast<size_t>(target.gradient);
        use.gradient = target.gradient;
        const ColorGradient& gradient = scene.gradients[effect];
        const uint8_t position =
            place(fixture, &Places::gradient, use.gradient, gradient.wholeFixtures,
                  gradientPositions, &Places::gradientPosition);
        use.gradientOffset =
            target.gradientOffset + spreadOffset(gradient.spread, position, gradients[effect]);
      }
      if (isUsed(ScenePart::Movement, target.movement)) {
        const auto effect = static_cast<size_t>(target.movement);
        use.movement = target.movement;
        use.motion = patch.profile(fixture).motion;
        const Movement& movement = scene.movements[effect];
        const uint8_t position =
            place(fixture, &Places::movement, use.movement, movement.wholeFixtures,
                  movementPositions, &Places::movementPosition);
        use.movementOffset =
            target.movementOffset + spreadOffset(movement.spread, position, movements[effect]);
      }
      if (isUsed(ScenePart::Brightness, target.dimmer)) {
        const auto effect = static_cast<size_t>(target.dimmer);
        use.dimmer = target.dimmer;
        const DimmerEffect& dimmer = scene.dimmers[effect];
        use.chasePosition = place(fixture, &Places::dimmer, use.dimmer, dimmer.wholeFixtures,
                                  dimmerPositions, &Places::dimmerPosition);
        use.dimmerOffset =
            target.dimmerOffset + spreadOffset(dimmer.spread, use.chasePosition, dimmers[effect]);
      }
    }
    if (!isCounting) break;
    gradients = gradientPositions;
    movements = movementPositions;
    dimmers = dimmerPositions;
  }
  chaseLengths = dimmers;
}

void ScenePlayer::start(const SceneInfo& info, const Scene& scene, const SceneUses& uses,
                        const BeatTime& time) {
  gradientPhases_.fill(Phase());
  movementPhases_.fill(Phase());
  dimmerPhases_.fill(Phase());
  // Without effects, all of them are new and begin with this beat.
  gradientCount_ = movementCount_ = dimmerCount_ = 0;
  replace(info, scene, uses, time);
}

void ScenePlayer::replace(const SceneInfo& info, const Scene& scene, const SceneUses& uses,
                          const BeatTime& time) {
  // Effects that are new or now take another number of beats begin on a beat.
  for (size_t i = 0; i < kMaxSceneEffects; ++i) {
    if (i >= gradientCount_ || gradients_[i].beatsPerColor != scene.gradients[i].beatsPerColor) {
      gradientBeats_[i].start(time);
    }
    if (i >= movementCount_ || movements_[i].beatsPerCycle != scene.movements[i].beatsPerCycle) {
      movementBeats_[i].start(time);
    }
    if (i >= dimmerCount_ || dimmers_[i].beatsPerCycle != scene.dimmers[i].beatsPerCycle) {
      dimmerBeats_[i].start(time);
    }
  }
  info_ = info;
  uses_ = uses;
  gradients_ = scene.gradients;
  movements_ = scene.movements;
  dimmers_ = scene.dimmers;
  gradientCount_ = scene.gradientCount;
  movementCount_ = scene.movementCount;
  dimmerCount_ = scene.dimmerCount;
  clearShares();
}

void ScenePlayer::advance(uint32_t elapsedMs, const EffectSpeed& speed, float maxFlashHz,
                          const BeatTime& time) {
  for (size_t i = 0; i < gradientCount_; ++i) {
    const ColorGradient& gradient = gradients_[i];
    const float flashHz = gradientShares_[i] ? maxFlashHz / 2.0F : maxFlashHz;
    if (gradient.beatsPerColor > 0) {
      // One flash takes two color changes: on and off.
      gradientBeats_[i].advance(time, gradient.beatsPerColor, gradient.colorCount,
                                flashHz * 2.0F);
      gradientPhases_[i] = phaseOf(gradientBeats_[i], gradient.cyclesPerSecond);
      continue;
    }
    const float cycles = gradient.cyclesPerSecond * speedOf(speed, gradient.followsTempo);
    gradientPhases_[i].advance(elapsedMs, gradient.limitedSpeed(cycles, flashHz));
  }
  for (size_t i = 0; i < movementCount_; ++i) {
    const Movement& movement = movements_[i];
    if (movement.beatsPerCycle > 0) {
      movementBeats_[i].advance(time, movement.beatsPerCycle, movement.beatSteps(),
                                std::numeric_limits<float>::infinity());
      movementPhases_[i] = phaseOf(movementBeats_[i], movement.cyclesPerSecond);
    } else {
      const float rounds = movement.cyclesPerSecond * speedOf(speed, movement.followsTempo);
      movementPhases_[i].advance(elapsedMs,
                                 rounds / static_cast<float>(movement.roundsPerCycle()));
    }
  }
  for (size_t i = 0; i < dimmerCount_; ++i) {
    const DimmerEffect& dimmer = dimmers_[i];
    const float limit = dimmer.maxSpeed(dimmerShares_[i] ? maxFlashHz / 2.0F : maxFlashHz);
    const uint32_t steps = dimmer.steps(uses_.chaseLengths[i]);
    if (dimmer.beatsPerCycle > 0) {
      dimmerBeats_[i].advance(time, dimmer.beatsPerCycle, steps, limit);
      dimmerPhases_[i] = phaseOf(dimmerBeats_[i], dimmer.cyclesPerSecond);
    } else {
      const float wanted = dimmer.cyclesPerSecond * speedOf(speed, dimmer.followsTempo);
      const float cycles = std::clamp(wanted, -limit, limit);
      dimmerPhases_[i].advance(elapsedMs, cycles / static_cast<float>(steps));
    }
  }
}

void ScenePlayer::render(size_t fixture, ScenePart part, FixtureState& state) const {
  const FixtureUse& use = uses_.fixtures[fixture];
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (partOf(capability) == part) state.set(capability, use.base.get(capability));
  }
  if (part == ScenePart::Color && use.gradient != kNone) {
    const auto index = static_cast<size_t>(use.gradient);
    const Rgb color = gradients_[index].sample(gradientPhases_[index].shifted(use.gradientOffset));
    state.set(Capability::Red, color.red)
        .set(Capability::Green, color.green)
        .set(Capability::Blue, color.blue);
  }
  if (part == ScenePart::Movement && use.movement != kNone) {
    const auto index = static_cast<size_t>(use.movement);
    const PanTilt position =
        movements_[index].sample(movementPhases_[index].shifted(use.movementOffset), use.motion);
    state.set(Capability::Pan, position.pan).set(Capability::Tilt, position.tilt);
  }
  if (part == ScenePart::Brightness && use.dimmer != kNone) {
    const auto index = static_cast<size_t>(use.dimmer);
    const DimmerEffect& dimmer = dimmers_[index];
    const bool isChase = dimmer.shape == DimmerShape::Chase;
    const uint32_t level =
        dimmer.sample(dimmerPhases_[index].shifted(isChase ? 0 : use.dimmerOffset),
                      use.chasePosition, uses_.chaseLengths[index]);
    const uint32_t base = state.get(Capability::Dimmer);
    state.set(Capability::Dimmer, static_cast<uint16_t>(base * level / kFullValue));
  }
}

void ScenePlayer::clearShares() {
  gradientShares_.fill(false);
  dimmerShares_.fill(false);
}

void ScenePlayer::shareGradient(size_t fixture) {
  gradientShares_[static_cast<size_t>(uses_.fixtures[fixture].gradient)] = true;
}

void ScenePlayer::shareDimmer(size_t fixture) {
  dimmerShares_[static_cast<size_t>(uses_.fixtures[fixture].dimmer)] = true;
}

bool ScenePlayer::changesColor(size_t fixture) const {
  const int8_t gradient = uses_.fixtures[fixture].gradient;
  return gradient != kNone && gradients_[static_cast<size_t>(gradient)].colorCount > 1;
}

bool ScenePlayer::changesBrightness(size_t fixture) const {
  return uses_.fixtures[fixture].dimmer != kNone;
}

}  // namespace uniglow

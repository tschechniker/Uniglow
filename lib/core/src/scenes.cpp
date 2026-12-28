// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/scenes.h"

#include <algorithm>
#include <limits>

namespace uniglow {

namespace {

constexpr uint32_t kFadeEnd = 65536;

Phase phaseOf(const BeatCycle& cycle, float direction) {
  return Phase(direction < 0.0F ? 0U - cycle.value() : cycle.value());
}

FixtureState blend(const FixtureState& from, const FixtureState& to, uint32_t progress) {
  FixtureState result;
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    const int64_t a = from.get(capability);
    const int64_t b = to.get(capability);
    const int64_t value = isDiscrete(capability) ? (progress < kFadeEnd / 2 ? a : b)
                                                 : a + (b - a) * progress / kFadeEnd;
    result.set(capability, static_cast<uint16_t>(value));
  }
  return result;
}

}  // namespace

bool Scene::isValid(size_t fixtureCount) const {
  if (assignmentCount > assignments.size() || gradientCount > gradients.size() ||
      movementCount > movements.size() || dimmerCount > dimmers.size()) {
    return false;
  }
  for (size_t i = 0; i < gradientCount; ++i) {
    if (!gradients[i].isValid()) return false;
  }
  for (size_t i = 0; i < movementCount; ++i) {
    if (!movements[i].isValid()) return false;
  }
  for (size_t i = 0; i < dimmerCount; ++i) {
    if (!dimmers[i].isValid()) return false;
  }
  std::array<bool, kMaxFixtures> used{};
  for (size_t i = 0; i < assignmentCount; ++i) {
    const FixtureAssignment& assignment = assignments[i];
    if (assignment.fixture >= std::min(fixtureCount, kMaxFixtures)) return false;
    if (used[assignment.fixture]) return false;
    used[assignment.fixture] = true;
    if (assignment.gradient < FixtureAssignment::kNone || assignment.gradient >= gradientCount ||
        assignment.movement < FixtureAssignment::kNone || assignment.movement >= movementCount ||
        assignment.dimmer < FixtureAssignment::kNone || assignment.dimmer >= dimmerCount) {
      return false;
    }
  }
  return true;
}

void ScenePlayer::start(const Scene& scene, const BeatTime& time) {
  scene_ = scene;
  gradientPhases_.fill(Phase());
  movementPhases_.fill(Phase());
  dimmerPhases_.fill(Phase());
  for (BeatCycle& cycle : gradientBeats_) cycle.start(time);
  for (BeatCycle& cycle : movementBeats_) cycle.start(time);
  for (BeatCycle& cycle : dimmerBeats_) cycle.start(time);
  prepare();
}

void ScenePlayer::replace(const Scene& scene, const BeatTime& time) {
  // Effects that are new or now take another number of beats begin on a beat.
  for (size_t i = 0; i < kMaxSceneEffects; ++i) {
    if (i >= scene_.gradientCount ||
        scene_.gradients[i].beatsPerColor != scene.gradients[i].beatsPerColor) {
      gradientBeats_[i].start(time);
    }
    if (i >= scene_.movementCount ||
        scene_.movements[i].beatsPerCycle != scene.movements[i].beatsPerCycle) {
      movementBeats_[i].start(time);
    }
    if (i >= scene_.dimmerCount ||
        scene_.dimmers[i].beatsPerCycle != scene.dimmers[i].beatsPerCycle) {
      dimmerBeats_[i].start(time);
    }
  }
  scene_ = scene;
  prepare();
}

void ScenePlayer::prepare() {
  gradientShares_.fill(false);
  dimmerShares_.fill(false);
  dimmerPositions_.fill(0);
  dimmerFixtures_.fill(0);
  for (size_t i = 0; i < scene_.assignmentCount; ++i) {
    const FixtureAssignment& assignment = scene_.assignments[i];
    if (assignment.dimmer != FixtureAssignment::kNone) {
      ++dimmerFixtures_[static_cast<size_t>(assignment.dimmer)];
      for (size_t k = 0; k < scene_.assignmentCount; ++k) {
        const FixtureAssignment& other = scene_.assignments[k];
        if (other.dimmer == assignment.dimmer && other.fixture < assignment.fixture) {
          ++dimmerPositions_[i];
        }
      }
    }
    if (assignment.gradient == FixtureAssignment::kNone ||
        assignment.dimmer == FixtureAssignment::kNone) {
      continue;
    }
    const auto gradient = static_cast<size_t>(assignment.gradient);
    if (scene_.gradients[gradient].colorCount < 2) continue;  // does not change
    gradientShares_[gradient] = true;
    dimmerShares_[static_cast<size_t>(assignment.dimmer)] = true;
  }
}

void ScenePlayer::advance(uint32_t elapsedMs, float speed, float maxFlashHz,
                          const BeatTime& time) {
  for (size_t i = 0; i < scene_.gradientCount; ++i) {
    const ColorGradient& gradient = scene_.gradients[i];
    const float flashHz = gradientShares_[i] ? maxFlashHz / 2.0F : maxFlashHz;
    if (gradient.beatsPerColor > 0) {
      // One flash takes two color changes: on and off.
      gradientBeats_[i].advance(time, gradient.beatsPerColor, gradient.colorCount,
                                flashHz * 2.0F);
      gradientPhases_[i] = phaseOf(gradientBeats_[i], gradient.cyclesPerSecond);
      continue;
    }
    gradientPhases_[i].advance(
        elapsedMs, gradient.limitedSpeed(gradient.cyclesPerSecond * speed, flashHz));
  }
  for (size_t i = 0; i < scene_.movementCount; ++i) {
    const Movement& movement = scene_.movements[i];
    if (movement.beatsPerCycle > 0) {
      movementBeats_[i].advance(time, movement.beatsPerCycle, movement.beatSteps(),
                                std::numeric_limits<float>::infinity());
      movementPhases_[i] = phaseOf(movementBeats_[i], movement.cyclesPerSecond);
    } else {
      movementPhases_[i].advance(elapsedMs, movement.cyclesPerSecond * speed);
    }
  }
  for (size_t i = 0; i < scene_.dimmerCount; ++i) {
    const DimmerEffect& dimmer = scene_.dimmers[i];
    const float limit = dimmer.maxSpeed(dimmerShares_[i] ? maxFlashHz / 2.0F : maxFlashHz);
    const uint32_t steps = dimmer.steps(dimmerFixtures_[i]);
    if (dimmer.beatsPerCycle > 0) {
      dimmerBeats_[i].advance(time, dimmer.beatsPerCycle, steps, limit);
      dimmerPhases_[i] = phaseOf(dimmerBeats_[i], dimmer.cyclesPerSecond);
    } else {
      const float cycles = std::clamp(dimmer.cyclesPerSecond * speed, -limit, limit);
      dimmerPhases_[i].advance(elapsedMs, cycles / static_cast<float>(steps));
    }
  }
}

void ScenePlayer::render(FixtureStates& states) const {
  states.fill(FixtureState());
  for (size_t i = 0; i < scene_.assignmentCount; ++i) {
    const FixtureAssignment& assignment = scene_.assignments[i];
    FixtureState& state = states[assignment.fixture];
    state = assignment.base;
    if (assignment.gradient != FixtureAssignment::kNone) {
      const auto index = static_cast<size_t>(assignment.gradient);
      const Rgb color = scene_.gradients[index].sample(
          gradientPhases_[index].shifted(assignment.gradientOffset));
      state.set(Capability::Red, color.red)
          .set(Capability::Green, color.green)
          .set(Capability::Blue, color.blue);
    }
    if (assignment.movement != FixtureAssignment::kNone) {
      const auto index = static_cast<size_t>(assignment.movement);
      const PanTilt position = scene_.movements[index].sample(
          movementPhases_[index].shifted(assignment.movementOffset));
      state.set(Capability::Pan, position.pan).set(Capability::Tilt, position.tilt);
    }
    if (assignment.dimmer != FixtureAssignment::kNone) {
      const auto index = static_cast<size_t>(assignment.dimmer);
      const DimmerEffect& dimmer = scene_.dimmers[index];
      const bool isChase = dimmer.shape == DimmerShape::Chase;
      const uint32_t level = dimmer.sample(
          dimmerPhases_[index].shifted(isChase ? 0 : assignment.dimmerOffset),
          dimmerPositions_[i], dimmerFixtures_[index]);
      const uint32_t base = state.get(Capability::Dimmer);
      state.set(Capability::Dimmer, static_cast<uint16_t>(base * level / kFullValue));
    }
  }
}

void SceneMixer::start(const Scene& scene, uint32_t fadeMs, const BeatTime& time) {
  fromFrozen_ = !hasScene_ || isFading();
  if (fromFrozen_) {
    frozen_ = output_;
  } else {
    previous_ = current_;
  }
  current_.start(scene, time);
  hasScene_ = true;
  fadeMs_ = fadeMs;
  elapsedMs_ = 0;
  render();
}

void SceneMixer::replace(const Scene& scene, const BeatTime& time) {
  frozen_ = output_;
  fromFrozen_ = true;
  current_.replace(scene, time);
  hasScene_ = true;
  fadeMs_ = kReplaceFadeMs;
  elapsedMs_ = 0;
  render();
}

void SceneMixer::advance(uint32_t elapsedMs, float speed, float maxFlashHz,
                         const BeatTime& time) {
  if (isFading()) {
    elapsedMs_ += std::min(elapsedMs, fadeMs_ - elapsedMs_);  // cannot overflow
    if (!fromFrozen_) previous_.advance(elapsedMs, speed, maxFlashHz, time);
  }
  current_.advance(elapsedMs, speed, maxFlashHz, time);
  render();
}

void SceneMixer::render() {
  current_.render(output_);
  if (!isFading()) return;

  if (!fromFrozen_) previous_.render(from_);
  const FixtureStates& from = fromFrozen_ ? frozen_ : from_;
  const auto progress = static_cast<uint32_t>(uint64_t{elapsedMs_} * kFadeEnd / fadeMs_);
  for (size_t i = 0; i < output_.size(); ++i) output_[i] = blend(from[i], output_[i], progress);
}

}  // namespace uniglow

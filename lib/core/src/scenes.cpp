// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/scenes.h"

#include <algorithm>

namespace uniglow {

namespace {

constexpr uint32_t kFadeEnd = 65536;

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
      movementCount > movements.size()) {
    return false;
  }
  for (size_t i = 0; i < gradientCount; ++i) {
    if (!gradients[i].isValid()) return false;
  }
  for (size_t i = 0; i < movementCount; ++i) {
    if (!movements[i].isValid()) return false;
  }
  std::array<bool, kMaxFixtures> used{};
  for (size_t i = 0; i < assignmentCount; ++i) {
    const FixtureAssignment& assignment = assignments[i];
    if (assignment.fixture >= std::min(fixtureCount, kMaxFixtures)) return false;
    if (used[assignment.fixture]) return false;
    used[assignment.fixture] = true;
    if (assignment.gradient < FixtureAssignment::kNone || assignment.gradient >= gradientCount ||
        assignment.movement < FixtureAssignment::kNone || assignment.movement >= movementCount) {
      return false;
    }
  }
  return true;
}

void ScenePlayer::start(const Scene& scene) {
  scene_ = scene;
  gradientPhases_.fill(Phase());
  movementPhases_.fill(Phase());
}

void ScenePlayer::advance(uint32_t elapsedMs, float speed, float maxFlashHz) {
  for (size_t i = 0; i < scene_.gradientCount; ++i) {
    const ColorGradient& gradient = scene_.gradients[i];
    gradientPhases_[i].advance(
        elapsedMs, gradient.limitedSpeed(gradient.cyclesPerSecond * speed, maxFlashHz));
  }
  for (size_t i = 0; i < scene_.movementCount; ++i) {
    movementPhases_[i].advance(elapsedMs, scene_.movements[i].cyclesPerSecond * speed);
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
  }
}

void SceneMixer::start(const Scene& scene) {
  fromFrozen_ = !hasScene_ || isFading();
  if (fromFrozen_) {
    frozen_ = output_;
  } else {
    previous_ = current_;
  }
  current_.start(scene);
  hasScene_ = true;
  fadeMs_ = scene.fadeMs;
  elapsedMs_ = 0;
  render();
}

void SceneMixer::replace(const Scene& scene) {
  frozen_ = output_;
  fromFrozen_ = true;
  current_.replace(scene);
  hasScene_ = true;
  fadeMs_ = kReplaceFadeMs;
  elapsedMs_ = 0;
  render();
}

void SceneMixer::advance(uint32_t elapsedMs, float speed, float maxFlashHz) {
  if (isFading()) {
    elapsedMs_ += std::min(elapsedMs, fadeMs_ - elapsedMs_);  // cannot overflow
    if (!fromFrozen_) previous_.advance(elapsedMs, speed, maxFlashHz);
  }
  current_.advance(elapsedMs, speed, maxFlashHz);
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

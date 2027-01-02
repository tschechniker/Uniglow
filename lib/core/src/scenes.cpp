// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/scenes.h"

#include <algorithm>

namespace uniglow {

namespace {

bool isEffect(int8_t index, uint8_t count) {
  return index >= SceneTarget::kNone && index < static_cast<int>(count);
}

template <typename T, size_t N>
bool areValid(const std::array<T, N>& effects, uint8_t count) {
  return count <= N && std::all_of(effects.begin(), effects.begin() + count,
                                   [](const T& effect) { return effect.isValid(); });
}

}  // namespace

ScenePart partOf(Capability capability) {
  switch (capability) {
    case Capability::Dimmer:
    case Capability::Shutter:
      return ScenePart::Brightness;
    case Capability::Pan:
    case Capability::Tilt:
      return ScenePart::Movement;
    case Capability::Gobo:
    case Capability::Zoom:
    case Capability::Focus:
    case Capability::Iris:
    case Capability::Frost:
    case Capability::GoboRotation:
    case Capability::Prism:
    case Capability::PrismRotation:
      return ScenePart::Beam;
    default:
      return ScenePart::Color;
  }
}

bool suits(CapabilitySet capabilities, ScenePart part) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (!capabilities.has(capability)) continue;
    if (partOf(capability) == part) return true;
    if (part == ScenePart::Brightness && isEmitter(capability)) return true;
  }
  return false;
}

bool SceneAutomation::isValid() const {
  return std::any_of(energy.begin(), energy.end(), [](bool fits) { return fits; });
}

uint8_t SceneAutomation::distance(EnergyLevel level) const {
  const auto wanted = static_cast<size_t>(level);
  size_t smallest = kEnergyLevelCount;
  for (size_t i = 0; i < energy.size(); ++i) {
    if (energy[i]) smallest = std::min(smallest, i > wanted ? i - wanted : wanted - i);
  }
  return static_cast<uint8_t>(smallest);
}

int8_t Scene::findGobo(const Name& wanted) {
  size_t index = 0;
  while (index < goboCount && gobos[index].view() != wanted.view()) ++index;
  if (index == gobos.size()) return SceneTarget::kNone;
  if (index == goboCount) gobos[goboCount++] = wanted;
  return static_cast<int8_t>(index);
}

bool Scene::chooseGobo(SceneTarget& target, const Name& wanted) {
  const int8_t index = findGobo(wanted);
  if (index == SceneTarget::kNone) return false;
  target.choose(Capability::Gobo, 0);
  target.gobo = index;
  return true;
}

bool Scene::addGobo(BeamEffect& effect, const Name& wanted) {
  if (effect.goboCount >= effect.gobos.size()) return false;
  const int8_t index = findGobo(wanted);
  if (index == SceneTarget::kNone) return false;
  effect.gobos[effect.goboCount++].name = index;
  return true;
}

bool Scene::isValid() const {
  if (!automation.isValid()) return false;
  if (std::none_of(parts.begin(), parts.end(), [](bool part) { return part; })) return false;
  if (targetCount > targets.size() || !areValid(gradients, gradientCount) ||
      !areValid(movements, movementCount) || !areValid(dimmers, dimmerCount) ||
      !areValid(beams, beamCount) || goboCount > gobos.size()) {
    return false;
  }
  CapabilitySet changed;
  for (size_t i = 0; i < beamCount; ++i) {
    const BeamEffect& effect = beams[i];
    if (changed.has(effect.capability)) return false;
    changed.add(effect.capability);
    if (effect.capability != Capability::Gobo) continue;
    if (!std::all_of(effect.gobos.begin(), effect.gobos.begin() + effect.goboCount,
                     [&](const auto& step) { return isEffect(step.name, goboCount); })) {
      return false;
    }
  }
  for (size_t i = 0; i < targetCount; ++i) {
    const SceneTarget& target = targets[i];
    if (target.id == 0 || !isEffect(target.gradient, gradientCount) ||
        !isEffect(target.movement, movementCount) || !isEffect(target.dimmer, dimmerCount) ||
        !isEffect(target.gobo, goboCount)) {
      return false;
    }
    for (size_t k = 0; k < i; ++k) {
      if (targets[k].isGroup == target.isGroup && targets[k].id == target.id) return false;
    }
  }
  return true;
}

bool Scene::hasTarget(bool isGroup, uint32_t id) const {
  return std::any_of(
      targets.begin(), targets.begin() + targetCount,
      [&](const SceneTarget& target) { return target.isGroup == isGroup && target.id == id; });
}

void Scene::removeTarget(bool isGroup, uint32_t id) {
  const auto begin = targets.begin();
  const auto end = std::remove_if(
      begin, begin + targetCount,
      [&](const SceneTarget& target) { return target.isGroup == isGroup && target.id == id; });
  targetCount = static_cast<uint8_t>(end - begin);
}

}  // namespace uniglow

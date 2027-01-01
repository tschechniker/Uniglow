// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/layers.h"

#include <algorithm>

#include "uniglow/player.h"

namespace uniglow {

namespace {

constexpr std::array<ScenePart, kScenePartCount> kParts = {
    ScenePart::Color, ScenePart::Brightness, ScenePart::Movement, ScenePart::Beam};

bool isInGroup(const Show& show, size_t group, size_t fixture) {
  return group == kAllGroups || (group < show.groupCount && show.groups[group].contains(fixture));
}

// Calls visit(fixture, part) for every layer that the scene controls.
template <typename Visit>
void forEachLayer(const Show& show, const Scene& scene, Visit visit) {
  const SceneCast cast = castOf(show, scene);
  for (size_t i = 0; i < cast.count; ++i) {
    const size_t fixture = cast.members[i].fixture;
    for (const ScenePart part : kParts) {
      if (scene.controls(part) && suits(show.patch.capabilities(fixture), part)) visit(fixture, part);
    }
  }
}

}  // namespace

void startScene(LayerTable& layers, const Show& show, size_t scene, size_t group) {
  if (scene >= show.sceneCount) return;
  forEachLayer(show, show.scenes[scene], [&](size_t fixture, ScenePart part) {
    if (isInGroup(show, group, fixture)) layers.set(fixture, part, show.sceneInfo[scene].id);
  });
}

bool addToLook(LayerTable& layers, LayerSet& taken, const Show& show, size_t scene) {
  if (scene >= show.sceneCount) return false;
  bool hasLayers = false;
  bool isFree = true;
  forEachLayer(show, show.scenes[scene], [&](size_t fixture, ScenePart part) {
    if (layers.get(fixture, part) == LayerTable::kOff) return;
    hasLayers = true;
    if (taken[fixture][static_cast<size_t>(part)]) isFree = false;
  });
  if (!hasLayers || !isFree) return false;
  forEachLayer(show, show.scenes[scene], [&](size_t fixture, ScenePart part) {
    if (layers.get(fixture, part) == LayerTable::kOff) return;
    layers.set(fixture, part, show.sceneInfo[scene].id);
    taken[fixture][static_cast<size_t>(part)] = true;
  });
  return true;
}

void clearPart(LayerTable& layers, const Show& show, ScenePart part, size_t group) {
  const bool isBrightness = part == ScenePart::Brightness;
  for (size_t i = 0; i < show.patch.size(); ++i) {
    if (!show.patch.has(i) || !isInGroup(show, group, i)) continue;
    if (!suits(show.patch.capabilities(i), part)) continue;
    layers.set(i, part, isBrightness ? LayerTable::kOff : LayerTable::kNone);
  }
}

void startFirstScenes(LayerTable& layers, const Show& show) {
  for (size_t i = 0; i < show.sceneCount; ++i) {
    bool isFree = true;
    forEachLayer(show, show.scenes[i], [&](size_t fixture, ScenePart part) {
      if (layers.get(fixture, part) != LayerTable::kNone) isFree = false;
    });
    if (isFree) startScene(layers, show, i);
  }
}

bool isComplete(const LayerTable& layers, const Show& show, size_t scene) {
  if (scene >= show.sceneCount) return false;
  bool hasLayers = false;
  bool complete = true;
  forEachLayer(show, show.scenes[scene], [&](size_t fixture, ScenePart part) {
    hasLayers = true;
    if (layers.get(fixture, part) != show.sceneInfo[scene].id) complete = false;
  });
  return hasLayers && complete;
}

void cleanLayers(LayerTable& layers, const Show& show) {
  const LayerTable before = layers;
  for (size_t i = 0; i < kMaxFixtures; ++i) {
    const bool canBeOff =
        show.patch.has(i) && suits(show.patch.capabilities(i), ScenePart::Brightness);
    for (const ScenePart part : kParts) {
      const bool isOff = part == ScenePart::Brightness && layers.get(i, part) == LayerTable::kOff;
      if (!isOff || !canBeOff) layers.set(i, part, LayerTable::kNone);
    }
  }
  for (size_t i = 0; i < show.sceneCount; ++i) {
    const uint32_t id = show.sceneInfo[i].id;
    forEachLayer(show, show.scenes[i], [&](size_t fixture, ScenePart part) {
      if (before.get(fixture, part) == id) layers.set(fixture, part, id);
    });
  }
}

void joinGroup(LayerTable& layers, const Show& show, size_t group, const FixtureGroup& before) {
  if (group >= show.groupCount) return;
  const FixtureGroup& now = show.groups[group];
  const auto isNew = [&](size_t fixture) {
    return now.contains(fixture) && !before.contains(fixture);
  };
  const LayerTable old = layers;
  const auto join = [&](size_t fixture, ScenePart part, uint32_t scene) {
    const bool isFree = layers.get(fixture, part) == LayerTable::kNone;
    if (isFree && suits(show.patch.capabilities(fixture), part)) layers.set(fixture, part, scene);
  };
  for (size_t i = 0; i < before.fixtureCount; ++i) {
    const size_t model = before.fixtures[i];
    if (!now.contains(model)) continue;
    for (const ScenePart part : kParts) {
      const uint32_t id = old.get(model, part);
      if (id == LayerTable::kNone) continue;
      if (id == LayerTable::kOff) {
        for (size_t k = 0; k < now.fixtureCount; ++k) {
          if (isNew(now.fixtures[k])) join(now.fixtures[k], part, id);
        }
        continue;
      }
      const size_t scene = show.findScene(id);
      if (scene == Show::kNotFound) continue;
      forEachLayer(show, show.scenes[scene], [&](size_t fixture, ScenePart controlled) {
        if (controlled == part && isNew(fixture)) join(fixture, part, id);
      });
    }
  }
}

}  // namespace uniglow

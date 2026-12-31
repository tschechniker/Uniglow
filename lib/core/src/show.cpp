// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/show.h"

namespace uniglow {

size_t Show::findFixture(uint32_t id) const {
  for (size_t i = 0; i < patch.size(); ++i) {
    if (patch.has(i) && fixtures[i].id == id) return i;
  }
  return kNotFound;
}

size_t Show::findScene(uint32_t id) const {
  for (size_t i = 0; i < sceneCount; ++i) {
    if (sceneInfo[i].id == id) return i;
  }
  return kNotFound;
}

size_t Show::findGroup(uint32_t id) const {
  for (size_t i = 0; i < groupCount; ++i) {
    if (groupInfo[i].id == id) return i;
  }
  return kNotFound;
}

size_t Show::findSwitch(uint32_t id) const {
  for (size_t i = 0; i < switchCount; ++i) {
    if (switches[i].id == id) return i;
  }
  return kNotFound;
}

size_t Show::findControllable(uint32_t id) const {
  const size_t index = findFixture(id);
  return index == kNotFound || patch.capabilities(index).isEmpty() ? kNotFound : index;
}

void Show::clear() {
  while (patch.size() > 0) patch.remove(patch.size() - 1);
  sceneCount = 0;
  groupCount = 0;
  switchCount = 0;
}

}  // namespace uniglow

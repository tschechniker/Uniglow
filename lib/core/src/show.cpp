// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/show.h"

#include <algorithm>

namespace uniglow {

bool FixtureGroup::contains(size_t fixture) const {
  const auto begin = fixtures.begin();
  const auto end = begin + fixtureCount;
  return std::find(begin, end, fixture) != end;
}

bool FixtureGroup::add(size_t fixture) {
  if (fixture >= kMaxFixtures || fixtureCount >= fixtures.size() || contains(fixture)) return false;
  fixtures[fixtureCount++] = static_cast<uint8_t>(fixture);
  return true;
}

void FixtureGroup::remove(size_t fixture) {
  const auto begin = fixtures.begin();
  fixtureCount = static_cast<uint8_t>(std::remove(begin, begin + fixtureCount, fixture) - begin);
}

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

void Show::clear() {
  while (patch.size() > 0) patch.remove(patch.size() - 1);
  sceneCount = 0;
  groupCount = 0;
}

}  // namespace uniglow

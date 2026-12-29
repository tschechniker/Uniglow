// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/groups.h"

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

}  // namespace uniglow

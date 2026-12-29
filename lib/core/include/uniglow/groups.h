// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "uniglow/fixtures.h"
#include "uniglow/name.h"

namespace uniglow {

// Fixtures that belong together, in an order chosen by the user. A fixture may
// be in several groups, and a group may be empty.
struct FixtureGroup {
  Name name;
  std::array<uint8_t, kMaxFixtures> fixtures{};  // indexes in the patch
  uint8_t fixtureCount = 0;

  bool contains(size_t fixture) const;
  // Appends a fixture. Returns false if it is already there or does not fit.
  bool add(size_t fixture);
  // Keeps the order of the others.
  void remove(size_t fixture);
};

}  // namespace uniglow

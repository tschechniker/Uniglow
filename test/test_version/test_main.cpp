// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cstdio>

#include "uniglow/version.h"

void setUp() {}
void tearDown() {}

// The release workflow sets the number, so only the format is fixed.
static void test_version_has_three_numbers() {
  unsigned major = 0;
  unsigned minor = 0;
  unsigned patch = 0;
  char rest = 0;
  TEST_ASSERT_EQUAL_INT(
      3, std::sscanf(uniglow::version(), "%u.%u.%u%c", &major, &minor, &patch, &rest));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_version_has_three_numbers);
  return UNITY_END();
}

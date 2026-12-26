// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include "uniglow/version.h"

void setUp() {}
void tearDown() {}

static void test_version_is_set() { TEST_ASSERT_EQUAL_STRING("0.1.0", uniglow::version()); }

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_version_is_set);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <string>

#include "uniglow/name.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static void test_name_accepts_printable_text() {
  Name name;
  TEST_ASSERT_EQUAL_STRING("", name.c_str());
  TEST_ASSERT_TRUE(name.set("Bühne links 🎭"));
  TEST_ASSERT_EQUAL_STRING("Bühne links 🎭", name.c_str());
  TEST_ASSERT_TRUE(name.set("A"));
  TEST_ASSERT_EQUAL_STRING("A", name.c_str());
}

static void test_name_length_is_limited() {
  Name name;
  TEST_ASSERT_TRUE(name.set(std::string(32, 'x')));
  TEST_ASSERT_FALSE(name.set(std::string(33, 'y')));
  TEST_ASSERT_EQUAL_STRING(std::string(32, 'x').c_str(), name.c_str());
  TEST_ASSERT_FALSE(name.set(""));
  TEST_ASSERT_FALSE(name.set("   "));
}

static void test_broken_utf8_is_rejected() {
  const std::string broken[] = {
      "\x80",          "\xC3",         "\xC3(",             // stray, cut off, wrong continuation
      "\xC0\xAF",      "\xE0\x80\xAF", "\xF0\x80\x80\xAF",  // overlong
      "\xED\xA0\x80",                                       // surrogate
      "\xF4\x90\x80\x80", "\xFF",      "\xF0\x9F\x8E",      // too large, invalid, cut off
      "a\nb",          "\x7F",         "\xC2\x85",          // control characters
      std::string("a\0b", 3)};
  for (const std::string& text : broken) TEST_ASSERT_FALSE(isPrintableUtf8(text));
  TEST_ASSERT_TRUE(isPrintableUtf8("\xF4\x8F\xBF\xBF"));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_name_accepts_printable_text);
  RUN_TEST(test_name_length_is_limited);
  RUN_TEST(test_broken_utf8_is_rejected);
  return UNITY_END();
}

// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <cmath>
#include <limits>
#include <string>

#include "uniglow/json.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static JsonDocument document;

static void expect(JsonError error, const std::string& text) {
  // An exact heap copy lets the address sanitizer find reads past the end.
  const std::string copy(text);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(error), static_cast<int>(document.parse(copy)),
                                text.substr(0, 80).c_str());
  TEST_ASSERT_EQUAL(error == JsonError::None, document.root().exists());
}

static void test_reads_all_types() {
  const std::string text =
      R"( {"a": [1, -2.5e1, true, false, null, "x"], "b": {"c": {}}, "d": []} )";
  TEST_ASSERT_TRUE(document.parse(text) == JsonError::None);
  const JsonValue root = document.root();
  TEST_ASSERT_EQUAL_size_t(3, root.size());
  JsonValue item = root["a"].first();
  double number = 0;
  TEST_ASSERT_TRUE(item.get(number));
  TEST_ASSERT_TRUE(number == 1.0);
  item = item.next();
  TEST_ASSERT_TRUE(item.get(number));
  TEST_ASSERT_TRUE(number == -25.0);
  item = item.next();
  bool flag = false;
  TEST_ASSERT_TRUE(item.get(flag));
  TEST_ASSERT_TRUE(flag);
  item = item.next();
  TEST_ASSERT_TRUE(item.get(flag));
  TEST_ASSERT_FALSE(flag);
  item = item.next();
  TEST_ASSERT_TRUE(item.is(JsonType::Null));
  item = item.next();
  TEST_ASSERT_TRUE(item.is(JsonType::String));
  TEST_ASSERT_FALSE(item.next().exists());
  TEST_ASSERT_TRUE(root["b"]["c"].is(JsonType::Object));
  TEST_ASSERT_EQUAL_size_t(0, root["b"]["c"].size());
  TEST_ASSERT_EQUAL_size_t(0, root["d"].size());
}

static void test_iterates_over_members_with_nested_values() {
  TEST_ASSERT_TRUE(document.parse(R"({"a":{"x":[1,{"y":2}]},"b":"b","c":3})") == JsonError::None);
  std::string keys;
  for (JsonValue v = document.root().first(); v.exists(); v = v.next()) keys += v.key();
  TEST_ASSERT_EQUAL_STRING("abc", keys.c_str());
}

static void test_missing_and_mismatched_values_fail() {
  TEST_ASSERT_TRUE(document.parse(R"({"n":1.5,"s":"1","neg":-1,"big":4294967296,"max":4294967295,
      "huge":1e999})") == JsonError::None);
  const JsonValue root = document.root();
  uint32_t whole = 7;
  bool flag = true;
  double number = 7;
  TEST_ASSERT_FALSE(root["none"].exists());
  TEST_ASSERT_FALSE(root["none"]["deeper"].first().next().get(whole));
  TEST_ASSERT_FALSE(root["n"].get(whole));
  TEST_ASSERT_FALSE(root["s"].get(whole));
  TEST_ASSERT_FALSE(root["neg"].get(whole));
  TEST_ASSERT_FALSE(root["big"].get(whole));
  TEST_ASSERT_FALSE(root["n"].get(flag));
  TEST_ASSERT_FALSE(root["huge"].get(number));
  TEST_ASSERT_EQUAL_UINT32(7, whole);
  TEST_ASSERT_TRUE(number == 7.0);
  TEST_ASSERT_TRUE(root["max"].get(whole));
  TEST_ASSERT_EQUAL_UINT32(4294967295U, whole);
  TEST_ASSERT_TRUE(document.root().key().empty());
}

static void test_unescapes_text() {
  TEST_ASSERT_TRUE(document.parse(R"(["\"\\\/\b\f\n\r\t","\u00fc\u20ac\ud83c\udfad","\u0000"])") ==
                   JsonError::None);
  char buffer[16];
  std::string_view text;
  JsonValue item = document.root().first();
  TEST_ASSERT_TRUE(item.getText(buffer, sizeof(buffer), text));
  TEST_ASSERT_TRUE(text == "\"\\/\b\f\n\r\t");
  TEST_ASSERT_FALSE(item.getText(buffer, 7, text));
  item = item.next();
  TEST_ASSERT_TRUE(item.getText(buffer, 9, text));
  TEST_ASSERT_TRUE(text == "ü€🎭");
  TEST_ASSERT_FALSE(item.getText(buffer, 8, text));
  TEST_ASSERT_FALSE(item.next().getText(buffer, sizeof(buffer), text));
}

static void test_rejects_broken_input() {
  const char* const broken[] = {
      "",        " ",       "{",        "[",         "}",         "[1,]",     "[,1]",
      "[1 2]",   "{\"a\"}", "{\"a\":}", "{a:1}",     "{1:2}",     "{\"a\":1,}",
      "01",      "1.",      ".5",       "+1",        "-",         "1e",       "1e+",
      "0x10",    "NaN",     "Infinity", "tru",       "truee",     "nul",      "'a'",
      "\"a",     "\"\\\"",  "\"\\x\"",  "\"\\u12\"", "\"\\u12g4\"", "\"\\ud800\"", "\"\\udc00\"",
      "\"\\ud800\\u0041\"", "\"a\nb\"", "\"\x80\"",  "\"\xED\xA0\x80\"", "1 1",   "[1]]",
      "// x\n1", "\xEF\xBB\xBF{}"};
  for (const char* text : broken) expect(JsonError::Syntax, text);
  expect(JsonError::Syntax, std::string("1\0", 2));
  expect(JsonError::Syntax, std::string("\"\0\"", 3));
}

static void test_rejects_every_truncation() {
  const std::string text = R"({"a":[1.5e3,true,null,{"b":"\u00fc\ud83c\udfad\n"}],"c":false})";
  expect(JsonError::None, text);
  for (size_t length = 0; length < text.size(); ++length) {
    expect(JsonError::Syntax, text.substr(0, length));
  }
}

// Changes every byte to every value. Nothing may crash or read out of bounds.
static void test_survives_every_changed_byte() {
  const std::string text = R"({"a":[1.5e3,true,{"b":"\u00fc\ud83c\udfad"}],"c":-0})";
  char buffer[8];
  for (size_t i = 0; i < text.size(); ++i) {
    for (int byte = 0; byte < 256; ++byte) {
      std::string changed = text;
      changed[i] = static_cast<char>(byte);
      if (document.parse(changed) != JsonError::None) continue;
      for (JsonValue v = document.root().first(); v.exists(); v = v.next()) {
        std::string_view unescaped;
        double number = 0;
        v.getText(buffer, sizeof(buffer), unescaped);
        v.get(number);
        for (JsonValue w = v.first(); w.exists(); w = w.next()) w.get(number);
      }
    }
  }
}

static void test_limits() {
  const auto repeat = [](const std::string& part, size_t count) {
    std::string result;
    for (size_t i = 0; i < count; ++i) result += part;
    return result;
  };
  expect(JsonError::None, repeat("[", kMaxJsonDepth) + repeat("]", kMaxJsonDepth));
  expect(JsonError::TooDeep, repeat("[", kMaxJsonDepth + 1) + repeat("]", kMaxJsonDepth + 1));
  expect(JsonError::TooDeep, repeat("{\"a\":", 3000));

  expect(JsonError::None, "\"" + repeat("x", kMaxJsonBytes - 2) + "\"");
  expect(JsonError::TooLarge, "\"" + repeat("x", kMaxJsonBytes - 1) + "\"");

  expect(JsonError::None, "[1" + repeat(",1", kMaxJsonTokens - 2) + "]");
  expect(JsonError::TooComplex, "[1" + repeat(",1", kMaxJsonTokens - 1) + "]");

  std::string object = "{\"0\":0";
  for (size_t i = 1; i < kMaxJsonMembers; ++i) object += ",\"" + std::to_string(i) + "\":0";
  expect(JsonError::None, object + "}");
  expect(JsonError::TooComplex, object + ",\"x\":0}");
}

static void test_rejects_duplicate_keys() {
  expect(JsonError::DuplicateKey, R"({"a":1,"b":{"a":1},"a":2})");
  expect(JsonError::None, R"({"a":1,"b":{"a":1},"c":[{"a":1},{"a":1}]})");
}

static void test_document_can_be_reused_after_an_error() {
  expect(JsonError::Syntax, "[1,2");
  expect(JsonError::None, "[1,2]");
  TEST_ASSERT_EQUAL_size_t(2, document.root().size());
}

static std::string written(JsonWriter& json) {
  TEST_ASSERT_TRUE(json.ok());
  return std::string(json.text());
}

static void test_writes_nested_values() {
  char buffer[200];
  JsonWriter json(buffer, sizeof(buffer));
  json.beginObject().member("a", 1U).member("b", 0.25F).member("c", true).key("d").beginArray();
  json.value("x").beginObject().endObject().null().beginArray().endArray().endArray();
  json.member("e", "\"\\\n ü").endObject();
  TEST_ASSERT_EQUAL_STRING(
      R"({"a":1,"b":0.25,"c":true,"d":["x",{},null,[]],"e":"\"\\\u000a ü"})",
      written(json).c_str());
}

static void test_numbers_survive_a_round_trip() {
  const float numbers[] = {0.0F, 0.1F, -1.0F / 3.0F, 1e-30F, std::numeric_limits<float>::max(),
                           std::numeric_limits<float>::denorm_min()};
  for (const float number : numbers) {
    char buffer[40];
    JsonWriter json(buffer, sizeof(buffer));
    json.value(number);
    double result = 0;
    TEST_ASSERT_TRUE(document.parse(json.text()) == JsonError::None);
    TEST_ASSERT_TRUE(document.root().get(result));
    TEST_ASSERT_TRUE(static_cast<float>(result) == number);
  }
}

static void test_writer_reports_problems() {
  char buffer[12];
  for (size_t capacity = 0; capacity < 9; ++capacity) {
    JsonWriter json(buffer, capacity);
    json.beginObject().member("a", 123U).endObject();
    TEST_ASSERT_FALSE(json.ok());
    TEST_ASSERT_LESS_OR_EQUAL_size_t(capacity, json.text().size());
  }
  JsonWriter exact(buffer, 9);
  TEST_ASSERT_TRUE(exact.beginObject().member("a", 123U).endObject().ok());
  JsonWriter open(buffer, sizeof(buffer));
  TEST_ASSERT_FALSE(open.beginArray().ok());
  JsonWriter closed(buffer, sizeof(buffer));
  TEST_ASSERT_FALSE(closed.endArray().ok());
  JsonWriter infinite(buffer, sizeof(buffer));
  TEST_ASSERT_FALSE(infinite.value(static_cast<float>(INFINITY)).ok());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_all_types);
  RUN_TEST(test_iterates_over_members_with_nested_values);
  RUN_TEST(test_missing_and_mismatched_values_fail);
  RUN_TEST(test_unescapes_text);
  RUN_TEST(test_rejects_broken_input);
  RUN_TEST(test_rejects_every_truncation);
  RUN_TEST(test_survives_every_changed_byte);
  RUN_TEST(test_limits);
  RUN_TEST(test_rejects_duplicate_keys);
  RUN_TEST(test_document_can_be_reused_after_an_error);
  RUN_TEST(test_writes_nested_values);
  RUN_TEST(test_numbers_survive_a_round_trip);
  RUN_TEST(test_writer_reports_problems);
  return UNITY_END();
}

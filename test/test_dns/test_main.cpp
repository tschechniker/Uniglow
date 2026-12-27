// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <memory>
#include <string>

#include "uniglow/dns.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

constexpr std::array<uint8_t, 4> kAddress = {192, 168, 4, 1};

// Copies the input into its own allocation, so that tools can find reads
// behind the end.
static std::string answer(const std::string& query, size_t capacity = kMaxDnsBytes + 16) {
  const auto input = std::make_unique<uint8_t[]>(query.size());
  std::copy(query.begin(), query.end(), input.get());
  const auto output = std::make_unique<uint8_t[]>(capacity);
  const size_t size =
      answerDnsQuery(input.get(), query.size(), "uniglow", kAddress, output.get(), capacity);
  TEST_ASSERT_LESS_OR_EQUAL_size_t(capacity, size);
  return std::string(reinterpret_cast<const char*>(output.get()), size);
}

static std::string header(char flags = 1, char questions = 1) {
  return std::string("\x12\x34", 2) + flags + std::string(2, '\0') + questions +
         std::string(6, '\0');
}

static std::string question(const std::string& name, char type = 1) {
  std::string result;
  for (size_t start = 0; start < name.size();) {
    const size_t end = std::min(name.find('.', start), name.size());
    result += static_cast<char>(end - start);
    result += name.substr(start, end - start);
    start = end + 1;
  }
  return result + '\0' + std::string("\0", 1) + type + std::string("\0\1", 2);
}

static void test_knows_its_own_name() {
  for (const char* name : {"uniglow", "UNIglow"}) {
    const std::string query = header() + question(name);
    const std::string result = answer(query);
    TEST_ASSERT_EQUAL_size_t(query.size() + 16, result.size());
    TEST_ASSERT_TRUE(result.substr(0, 12) ==
                     std::string("\x12\x34\x85\x00\x00\x01\x00\x01\x00\x00\x00\x00", 12));
    TEST_ASSERT_TRUE(result.substr(12, query.size() - 12) == query.substr(12));
    TEST_ASSERT_TRUE(result.substr(query.size()) ==
                     std::string("\xC0\x0C\0\1\0\1\0\0\0\x3C\0\4\xC0\xA8\4\1", 16));
  }
}

static void test_other_types_have_no_answer() {
  for (const char type : {28, 65, 16}) {  // AAAA, HTTPS, TXT
    const std::string query = header() + question("uniglow", type);
    const std::string result = answer(query);
    TEST_ASSERT_EQUAL_size_t(query.size(), result.size());
    TEST_ASSERT_EQUAL_INT(0, result[3]);  // the name exists
    TEST_ASSERT_EQUAL_INT(0, result[7]);
  }
}

static void test_other_names_do_not_exist() {
  for (const char* name : {"captive.apple.com", "connectivitycheck.gstatic.com", "uniglow.com",
                           "www.uniglow", "uniglo", "uniglowx", ""}) {
    const std::string query = header() + question(name);
    const std::string result = answer(query);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(query.size(), result.size(), name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(3, result[3], name);
  }
}

static void test_ignores_additional_records() {
  const std::string query = header() + question("uniglow");
  std::string extended = query + std::string("\0\0\x29\x04\xD0\0\0\0\0\0\0", 11);
  extended[11] = 1;
  const std::string result = answer(extended);
  TEST_ASSERT_EQUAL_size_t(query.size() + 16, result.size());
  TEST_ASSERT_EQUAL_INT(0, result[11]);
}

static void test_rejects_every_truncation() {
  const std::string query = header() + question("uniglow");
  for (size_t size = 0; size < query.size(); ++size) {
    TEST_ASSERT_EQUAL_size_t(0, answer(query.substr(0, size)).size());
  }
}

static void test_survives_every_changed_byte() {
  const std::string query = header() + question("a.uniglow");
  for (size_t i = 0; i < query.size(); ++i) {
    for (int byte = 0; byte < 256; ++byte) {
      std::string changed = query;
      changed[i] = static_cast<char>(byte);
      answer(changed);
    }
  }
}

static void test_ignores_unusual_packets() {
  const std::string valid = question("uniglow");
  TEST_ASSERT_EQUAL_size_t(0, answer(header('\x81') + valid).size());  // an answer
  TEST_ASSERT_EQUAL_size_t(0, answer(header('\x29') + valid).size());  // an update
  TEST_ASSERT_EQUAL_size_t(0, answer(header('\x03') + valid).size());  // truncated
  TEST_ASSERT_EQUAL_size_t(0, answer(header(1, 0) + valid).size());
  TEST_ASSERT_EQUAL_size_t(0, answer(header(1, 2) + valid + valid).size());
  // A pointer to itself, and a label that is too long.
  TEST_ASSERT_EQUAL_size_t(0, answer(header() + std::string("\xC0\x0C\0\1\0\1", 6)).size());
  TEST_ASSERT_EQUAL_size_t(0, answer(header() + '\x40' + std::string(64, 'a') +
                                     std::string("\0\0\1\0\1", 5)).size());
  TEST_ASSERT_EQUAL_size_t(0, answer(header() + valid + std::string(500, 'a')).size());
}

static void test_limits_names_and_answers() {
  const std::string label = std::string("\x3F") + std::string(63, 'a');
  const std::string end("\0\0\1\0\1", 5);
  TEST_ASSERT_GREATER_THAN_size_t(0, answer(header() + label + label + label + end).size());
  TEST_ASSERT_EQUAL_size_t(0, answer(header() + label + label + label + label + end).size());

  const std::string query = header() + question("uniglow");
  TEST_ASSERT_EQUAL_size_t(query.size() + 16, answer(query, query.size() + 16).size());
  TEST_ASSERT_EQUAL_size_t(0, answer(query, query.size() + 15).size());
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_knows_its_own_name);
  RUN_TEST(test_other_types_have_no_answer);
  RUN_TEST(test_other_names_do_not_exist);
  RUN_TEST(test_ignores_additional_records);
  RUN_TEST(test_rejects_every_truncation);
  RUN_TEST(test_survives_every_changed_byte);
  RUN_TEST(test_ignores_unusual_packets);
  RUN_TEST(test_limits_names_and_answers);
  return UNITY_END();
}

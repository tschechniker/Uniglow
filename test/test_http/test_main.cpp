// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <string>

#include "uniglow/http.h"

using namespace uniglow;

void setUp() {}
void tearDown() {}

static int statusOf(const std::string& head) {
  const std::string copy(head);  // exact size, see test_json
  HttpRequest request;
  return parseHttpHead(copy, request);
}

static std::string withHeaders(const std::string& headers) {
  return "GET / HTTP/1.1\r\nHost: localhost\r\n" + headers + "\r\n";
}

static void test_reads_a_complete_request() {
  const std::string head =
      "PUT /api/scenes/3?x=1&y HTTP/1.1\r\nhOsT:localhost:8080\r\nContent-Length:  12 \r\n"
      "Content-Type: application/json; charset=utf-8\r\nOrigin: http://localhost:8080\r\n"
      "If-None-Match: \"abc\"\r\nX-Other: \xC3\xBC\t1\r\nConnection: close\r\n\r\n";
  HttpRequest request;
  TEST_ASSERT_EQUAL_UINT16(0, parseHttpHead(head, request));
  TEST_ASSERT_TRUE(request.method == HttpMethod::Put);
  TEST_ASSERT_TRUE(request.path == "/api/scenes/3");
  TEST_ASSERT_TRUE(request.query == "x=1&y");
  TEST_ASSERT_TRUE(request.host == "localhost:8080");
  TEST_ASSERT_TRUE(request.origin == "http://localhost:8080");
  TEST_ASSERT_TRUE(request.ifNoneMatch == "\"abc\"");
  TEST_ASSERT_EQUAL_UINT32(12, request.contentLength);
  TEST_ASSERT_TRUE(isJsonContentType(request.contentType));
  TEST_ASSERT_FALSE(request.keepAlive);
}

static void test_finds_the_end_in_every_split() {
  const std::string head = withHeaders("");
  for (size_t searched = 0; searched < head.size(); ++searched) {
    TEST_ASSERT_EQUAL_size_t(0, findHttpHeadEnd(head.substr(0, searched), 0));
    TEST_ASSERT_EQUAL_size_t(head.size(), findHttpHeadEnd(head + "body\r\n\r\n", searched));
  }
}

static void test_rejects_every_truncation() {
  const std::string head = withHeaders("Content-Length: 3\r\n");
  TEST_ASSERT_EQUAL_INT(0, statusOf(head));
  for (size_t length = 0; length < head.size(); ++length) {
    TEST_ASSERT_NOT_EQUAL(0, statusOf(head.substr(0, length)));
  }
}

static void test_survives_every_changed_byte() {
  const std::string head = withHeaders("Content-Length: 3\r\nOrigin: http://a\r\n");
  const HostPolicy policy(80);
  for (size_t i = 0; i < head.size(); ++i) {
    for (int byte = 0; byte < 256; ++byte) {
      std::string changed = head;
      changed[i] = static_cast<char>(byte);
      HttpRequest request;
      if (parseHttpHead(changed, request) == 0) policy.accepts(request);
    }
  }
}

static void test_rejects_broken_request_lines() {
  const auto line = [](const std::string& text) {
    return statusOf(text + "\r\nHost: localhost\r\n\r\n");
  };
  TEST_ASSERT_EQUAL_INT(0, line("GET / HTTP/1.1"));
  for (const char* text : {"", "GET", "GET /", "GET  / HTTP/1.1", "GET / HTTP/1.1 ", " GET / HTTP/1.1",
                           "GET x HTTP/1.1", "GET http://a/ HTTP/1.1", "GET /a b HTTP/1.1",
                           "GET /\x01 HTTP/1.1", "GET /\xC3\xBC HTTP/1.1", "GET /#a HTTP/1.1",
                           "GET / http/1.1", "GET / HTTP/11", "G(T / HTTP/1.1", "GET /\n HTTP/1.1"}) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(400, line(text), text);
  }
  TEST_ASSERT_EQUAL_INT(501, line("TRACE / HTTP/1.1"));
  TEST_ASSERT_EQUAL_INT(501, line("get / HTTP/1.1"));
  TEST_ASSERT_EQUAL_INT(505, line("GET / HTTP/1.0"));
  TEST_ASSERT_EQUAL_INT(505, line("GET / HTTP/2.0"));
}

static void test_rejects_broken_and_ambiguous_headers() {
  TEST_ASSERT_EQUAL_INT(400, statusOf("GET / HTTP/1.1\r\n\r\n"));  // no host
  for (const char* header :
       {"Host: other\r\n", "NoColon\r\n", ": x\r\n", "Bad Name: x\r\n", "Name : x\r\n",
        " folded\r\n", "X: a\nb\r\n", "X: a\x7F\r\n", "Content-Length: \r\n",
        "Content-Length: -1\r\n", "Content-Length: +1\r\n", "Content-Length: 1x\r\n",
        "Content-Length: 1, 1\r\n", "Content-Length: 1\r\nContent-Length: 1\r\n",
        "Origin: http://a\r\nOrigin: http://b\r\n",
        "Content-Type: a/b\r\nContent-Type: a/b\r\n"}) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(400, statusOf(withHeaders(header)), header);
  }
  TEST_ASSERT_EQUAL_INT(400, statusOf(withHeaders("") + "extra"));
  TEST_ASSERT_EQUAL_INT(400, statusOf(withHeaders(std::string("X: \0\r\n", 6))));
  TEST_ASSERT_EQUAL_INT(501, statusOf(withHeaders("Transfer-Encoding: chunked\r\n")));
  TEST_ASSERT_EQUAL_INT(417, statusOf(withHeaders("Expect: 100-continue\r\n")));
  TEST_ASSERT_EQUAL_INT(413, statusOf(withHeaders("Content-Length: 99999999999999999999\r\n")));
}

static void test_limits_the_size() {
  const std::string empty = withHeaders("X: \r\n");
  const std::string filler(kMaxHttpHeadBytes - empty.size(), 'x');
  TEST_ASSERT_EQUAL_INT(0, statusOf(withHeaders("X: " + filler + "\r\n")));
  TEST_ASSERT_EQUAL_INT(431, statusOf(withHeaders("X: " + filler + "x\r\n")));

  std::string headers;
  for (size_t i = 1; i < kMaxHttpHeaders; ++i) headers += "X: 1\r\n";
  TEST_ASSERT_EQUAL_INT(0, statusOf(withHeaders(headers)));
  TEST_ASSERT_EQUAL_INT(431, statusOf(withHeaders(headers + "X: 1\r\n")));
}

static bool accepts(const HostPolicy& policy, const char* host, const char* origin = nullptr) {
  HttpRequest request;
  request.host = host;
  request.hasOrigin = origin != nullptr;
  if (origin) request.origin = origin;
  return policy.accepts(request);
}

static void test_only_known_hosts_are_accepted() {
  HostPolicy policy(8080);
  for (const char* host : {"localhost:8080", "LocalHost:8080", "127.0.0.1:8080", "[::1]:8080"}) {
    TEST_ASSERT_TRUE_MESSAGE(accepts(policy, host), host);
  }
  for (const char* host :
       {"", ":", ":8080", "localhost", "localhost:", "localhost:80", "localhost:8080x", "[::1]",
        "localhost:08080000000", "evil.example:8080", "localhost.evil.example:8080",
        "192.168.1.5:8080", "a@localhost:8080"}) {
    TEST_ASSERT_FALSE_MESSAGE(accepts(policy, host), host);
  }
  TEST_ASSERT_TRUE(accepts(HostPolicy(80), "localhost"));
  TEST_ASSERT_TRUE(accepts(HostPolicy(80), "[::1]"));

  TEST_ASSERT_TRUE(policy.allow("Uniglow"));
  TEST_ASSERT_TRUE(accepts(policy, "uniglow:8080"));
  TEST_ASSERT_FALSE(policy.allow(""));
  TEST_ASSERT_FALSE(policy.allow("a:1"));
  TEST_ASSERT_FALSE(policy.allow("a/b"));
  TEST_ASSERT_FALSE(policy.allow(std::string(254, 'a')));
  for (size_t i = 1; i < HostPolicy::kMaxHosts; ++i) TEST_ASSERT_TRUE(policy.allow("x"));
  TEST_ASSERT_FALSE(policy.allow("x"));

  policy.allowAnyIpv4();
  TEST_ASSERT_TRUE(accepts(policy, "192.168.1.5:8080"));
  TEST_ASSERT_FALSE(accepts(policy, "evil.example:8080"));
}

static void test_localhost_can_be_refused() {
  HostPolicy policy(80, false);
  TEST_ASSERT_TRUE(policy.allow("192.168.4.1"));
  TEST_ASSERT_TRUE(policy.allow("uniglow"));
  for (const char* host : {"192.168.4.1", "192.168.4.1:80", "uniglow", "UNIGLOW:80"}) {
    TEST_ASSERT_TRUE_MESSAGE(accepts(policy, host), host);
  }
  for (const char* host : {"localhost", "127.0.0.1", "[::1]", "192.168.4.2", "uniglow.lan",
                           "uniglow:81", "captive.apple.com"}) {
    TEST_ASSERT_FALSE_MESSAGE(accepts(policy, host), host);
  }
}

static void test_origin_must_match_the_host() {
  const HostPolicy policy(8080);
  TEST_ASSERT_TRUE(accepts(policy, "localhost:8080", "http://localhost:8080"));
  for (const char* origin : {"", "null", "http://evil.example", "https://localhost:8080",
                             "http://localhost", "http://localhost:80801", "http://127.0.0.1:8080"}) {
    TEST_ASSERT_FALSE_MESSAGE(accepts(policy, "localhost:8080", origin), origin);
  }
}

static void test_ipv4_addresses() {
  for (const char* text : {"0.0.0.0", "192.168.1.20", "255.255.255.255"}) {
    TEST_ASSERT_TRUE_MESSAGE(isIpv4Address(text), text);
  }
  for (const char* text : {"", "1", "1.2.3", "1.2.3.", "1.2.3.4.", "1.2.3.4.5", "256.1.1.1", "01.2.3.4",
                           "a.b.c.d", "1..2.3", "1.2.3.4 "}) {
    TEST_ASSERT_FALSE_MESSAGE(isIpv4Address(text), text);
  }
}

static void test_json_content_type() {
  TEST_ASSERT_TRUE(isJsonContentType("Application/JSON"));
  TEST_ASSERT_TRUE(isJsonContentType("application/json ;charset=utf-8"));
  for (const char* type : {"", "text/plain", "application/jsonp", "text/plain;application/json"}) {
    TEST_ASSERT_FALSE(isJsonContentType(type));
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_a_complete_request);
  RUN_TEST(test_finds_the_end_in_every_split);
  RUN_TEST(test_rejects_every_truncation);
  RUN_TEST(test_survives_every_changed_byte);
  RUN_TEST(test_rejects_broken_request_lines);
  RUN_TEST(test_rejects_broken_and_ambiguous_headers);
  RUN_TEST(test_limits_the_size);
  RUN_TEST(test_only_known_hosts_are_accepted);
  RUN_TEST(test_localhost_can_be_refused);
  RUN_TEST(test_origin_must_match_the_host);
  RUN_TEST(test_ipv4_addresses);
  RUN_TEST(test_json_content_type);
  return UNITY_END();
}

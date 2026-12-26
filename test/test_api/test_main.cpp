// SPDX-License-Identifier: GPL-3.0-or-later
#include <unity.h>

#include <memory>
#include <string>

#include "uniglow/api.h"

using namespace uniglow;

static std::unique_ptr<Controller> controller;
static std::unique_ptr<Api> api;

void setUp() {
  controller = std::make_unique<Controller>();
  api = std::make_unique<Api>(*controller);
}
void tearDown() {}

static ApiResponse send(HttpMethod method, const char* path, const std::string& body = {},
                        const char* contentType = "application/json") {
  HttpRequest request;
  request.method = method;
  request.path = path;
  request.contentType = contentType;
  return api->handle(request, body);
}

static void expectError(uint16_t status, const char* code, const ApiResponse& response) {
  TEST_ASSERT_EQUAL_UINT16(status, response.status);
  const std::string start = std::string(R"({"error":{"code":")") + code + "\"";
  const std::string body(response.body);
  TEST_ASSERT_EQUAL_STRING(start.c_str(), body.substr(0, start.size()).c_str());
}

static void test_reads_the_state() {
  const ApiResponse response = send(HttpMethod::Get, "/api/state");
  TEST_ASSERT_EQUAL_UINT16(200, response.status);
  JsonDocument json;
  TEST_ASSERT_TRUE(json.parse(response.body) == JsonError::None);
  uint32_t scene = 0;
  TEST_ASSERT_TRUE(json.root()["scene"].get(scene));
  TEST_ASSERT_EQUAL_UINT32(1, scene);
  TEST_ASSERT_TRUE(json.root()["version"].is(JsonType::String));
}

static void test_changes_the_state() {
  const ApiResponse response =
      send(HttpMethod::Patch, "/api/state", R"({"scene":2,"master":0.4,"speed":4,"blackout":true})");
  TEST_ASSERT_EQUAL_UINT16(200, response.status);
  const std::string body(response.body);
  TEST_ASSERT_TRUE(body.find(R"("scene":2,"master":0.4,"speed":4,"blackout":true)") !=
                   std::string::npos);
  TEST_ASSERT_EQUAL_size_t(1, controller->live().scene);
  TEST_ASSERT_TRUE(controller->live().blackout);
}

static void test_rejects_invalid_states() {
  const uint32_t revision = controller->live().revision;
  const auto patch = [](const std::string& body) {
    return send(HttpMethod::Patch, "/api/state", body);
  };
  expectError(400, "invalid_value", patch(R"({"master":1.1})"));
  expectError(400, "invalid_value", patch(R"({"master":-0.1,"blackout":true})"));
  expectError(400, "invalid_value", patch(R"({"master":"1"})"));
  expectError(400, "invalid_value", patch(R"({"master":1e999})"));
  expectError(400, "invalid_value", patch(R"({"speed":1e300})"));
  expectError(400, "invalid_value", patch(R"({"speed":null})"));
  expectError(400, "invalid_value", patch(R"({"blackout":1})"));
  expectError(400, "invalid_value", patch(R"({"scene":1.5})"));
  expectError(404, "not_found", patch(R"({"scene":99,"blackout":true})"));
  expectError(400, "unknown_field", patch(R"({"blackout":true,"other":1})"));
  expectError(400, "invalid_json", patch("[]"));
  expectError(400, "invalid_json", patch(""));
  expectError(400, "invalid_json", patch(R"({"blackout":true)"));
  expectError(400, "invalid_json", patch(R"({"blackout":true,"blackout":false})"));
  expectError(400, "too_complex", patch("{\"scene\":" + std::string(20, '[')));
  expectError(413, "too_large", patch(std::string(kMaxJsonBytes + 1, ' ')));
  expectError(415, "json_required",
              send(HttpMethod::Patch, "/api/state", R"({"blackout":true})", "text/plain"));
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revision);
}

static void test_lists_scenes_and_fixtures() {
  TEST_ASSERT_TRUE(send(HttpMethod::Get, "/api/scenes").body ==
                   R"([{"id":1,"name":"Sunset"},{"id":2,"name":"Ocean"},{"id":3,"name":"Warm white"}])");
  const std::string fixtures(send(HttpMethod::Get, "/api/fixtures").body);
  TEST_ASSERT_TRUE(
      fixtures.find(R"({"id":2,"name":"Spot 2","address":5,"footprint":4,)"
                    R"("capabilities":["dimmer","red","green","blue"]})") != std::string::npos);
}

static void test_unknown_paths_and_methods() {
  expectError(404, "not_found", send(HttpMethod::Get, "/api/"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/state/"));
  expectError(405, "method_not_allowed", send(HttpMethod::Delete, "/api/state"));
  expectError(405, "method_not_allowed", send(HttpMethod::Post, "/api/scenes", "{}"));
  TEST_ASSERT_TRUE(Api::handlesPath("/api/x"));
  TEST_ASSERT_FALSE(Api::handlesPath("/api"));
}

static void test_frame_contains_all_fixtures() {
  for (uint32_t now = 0; now <= 3000; now += 25) controller->renderFrame(now);
  char buffer[2048];
  JsonWriter json(buffer, sizeof(buffer));
  api->writeFrame(json);
  TEST_ASSERT_TRUE(json.ok());
  JsonDocument document;
  TEST_ASSERT_TRUE(document.parse(json.text()) == JsonError::None);
  const JsonValue fixtures = document.root()["fixtures"];
  TEST_ASSERT_EQUAL_size_t(4, fixtures.size());
  const JsonValue first = fixtures.first();
  TEST_ASSERT_EQUAL_size_t(1 + kCapabilityCount, first.size());
  uint32_t dimmer = 0;
  TEST_ASSERT_TRUE(first.first().next().get(dimmer));
  TEST_ASSERT_EQUAL_UINT32(255, dimmer);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_state);
  RUN_TEST(test_changes_the_state);
  RUN_TEST(test_rejects_invalid_states);
  RUN_TEST(test_lists_scenes_and_fixtures);
  RUN_TEST(test_unknown_paths_and_methods);
  RUN_TEST(test_frame_contains_all_fixtures);
  return UNITY_END();
}

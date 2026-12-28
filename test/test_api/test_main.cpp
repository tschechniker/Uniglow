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
  bool savesShow = true;
  TEST_ASSERT_TRUE(json.root()["savesShow"].get(savesShow));
  TEST_ASSERT_FALSE(savesShow);  // there is no storage in this test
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
  const uint32_t revision = controller->live().revisions.any;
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
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revisions.any);
}

static void test_lists_scenes_and_fixtures() {
  TEST_ASSERT_EQUAL_size_t(
      0, send(HttpMethod::Get, "/api/scenes")
             .body.find(R"([{"id":1,"name":"Sunset","fadeMs":2000,"fadeBeats":4,"fixtures":[1,2,3,4]},)"));
  const std::string fixtures(send(HttpMethod::Get, "/api/fixtures").body);
  TEST_ASSERT_TRUE(
      fixtures.find(R"({"id":2,"name":"Spot 2","address":5,"footprint":4,)"
                    R"("channels":["dimmer","red","green","blue"]})") != std::string::npos);
  TEST_ASSERT_TRUE(fixtures.find(R"("channels":["pan","pan.fine","tilt","tilt.fine","dimmer",)") !=
                   std::string::npos);
}

static void test_unknown_paths_and_methods() {
  expectError(404, "not_found", send(HttpMethod::Get, "/api/"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/state/"));
  expectError(405, "method_not_allowed", send(HttpMethod::Delete, "/api/state"));
  for (const char* path : {"/api/scenes/", "/api/scenes/0", "/api/scenes/x", "/api/scenes/1/",
                           "/api/scenes/1/x", "/api/scenes/99999999999", "/api/fixtures/1/duplicate",
                           "/api/fixtures/-1", "/api/fixtures/99",
                           "/api/groups/1", "/api/groups/x", "/api/groups/1/duplicate"}) {
    expectError(404, "not_found", send(HttpMethod::Get, path));
  }
  expectError(404, "not_found", send(HttpMethod::Delete, "/api/scenes/99"));
  expectError(404, "not_found", send(HttpMethod::Post, "/api/scenes/99/duplicate", "{}"));
  for (const char* path : {"/api/scenes", "/api/fixtures", "/api/groups", "/api/settings",
                           "/api/simulation", "/api/effects"}) {
    expectError(405, "method_not_allowed", send(HttpMethod::Delete, path));
  }
  TEST_ASSERT_TRUE(Api::handlesPath("/api/x"));
  TEST_ASSERT_FALSE(Api::handlesPath("/api"));
}

static std::string bodyOf(const ApiResponse& response, uint16_t status = 200) {
  const std::string body(response.body);
  TEST_ASSERT_EQUAL_UINT16_MESSAGE(status, response.status, body.c_str());
  return body;
}

static std::string replaced(std::string text, const std::string& from, const std::string& to) {
  const size_t position = text.find(from);
  TEST_ASSERT_TRUE_MESSAGE(position != std::string::npos, from.c_str());
  return text.replace(position, from.size(), to);
}

static void test_scene_life_cycle() {
  const std::string scene = bodyOf(send(HttpMethod::Get, "/api/scenes/1"));
  const std::string renamed = replaced(scene, "Sunset", "Dawn");
  const std::string saved = bodyOf(send(HttpMethod::Put, "/api/scenes/1", renamed));
  TEST_ASSERT_TRUE(saved.find(R"("revision":2,"name":"Dawn")") != std::string::npos);
  expectError(409, "conflict", send(HttpMethod::Put, "/api/scenes/1", renamed));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/scenes/1", replaced(saved, "\"fadeMs\":2000", "\"fadeMs\":-1")));
  expectError(415, "json_required", send(HttpMethod::Put, "/api/scenes/1", saved, "text/plain"));
  // The size limit also holds for complete documents.
  expectError(413, "too_large",
              send(HttpMethod::Put, "/api/scenes/1", saved + std::string(kMaxJsonBytes, ' ')));
  for (size_t length = 0; length < saved.size(); length += 7) {
    expectError(400, "invalid_json",
                send(HttpMethod::Put, "/api/scenes/1", saved.substr(0, length)));
  }

  const std::string created = bodyOf(send(HttpMethod::Post, "/api/scenes", scene), 201);
  TEST_ASSERT_TRUE(created.find(R"("id":5,"revision":1,"name":"Sunset")") != std::string::npos);
  const std::string copy = bodyOf(send(HttpMethod::Post, "/api/scenes/5/duplicate", "{}"), 201);
  TEST_ASSERT_TRUE(copy.find(R"("id":6,"revision":1,"name":"Sunset 2")") != std::string::npos);
  bodyOf(send(HttpMethod::Delete, "/api/scenes/5"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/scenes/5"));
}

static void test_fixture_life_cycle() {
  const std::string fixture = bodyOf(send(HttpMethod::Get, "/api/fixtures/2"));
  const auto at = [&](const char* address) {
    return replaced(fixture, "\"address\":5", std::string("\"address\":") + address);
  };
  expectError(409, "overlap", send(HttpMethod::Post, "/api/fixtures", fixture));
  expectError(400, "out_of_range", send(HttpMethod::Post, "/api/fixtures", at("510")));
  expectError(400, "out_of_range", send(HttpMethod::Post, "/api/fixtures", at("513")));
  expectError(400, "out_of_range", send(HttpMethod::Post, "/api/fixtures", at("0")));
  const std::string created = bodyOf(send(HttpMethod::Post, "/api/fixtures", at("509")), 201);
  TEST_ASSERT_TRUE(created.find(R"("id":5,"revision":1)") != std::string::npos);
  const std::string moved = bodyOf(send(HttpMethod::Put, "/api/fixtures/2", at("100")));
  TEST_ASSERT_TRUE(moved.find(R"("revision":2)") != std::string::npos);
  expectError(409, "conflict", send(HttpMethod::Put, "/api/fixtures/2", at("200")));
  bodyOf(send(HttpMethod::Delete, "/api/fixtures/2"));
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/scenes"))
                       .find(R"("fixtures":[1,3,4])") != std::string::npos);
}

static void test_group_life_cycle() {
  TEST_ASSERT_EQUAL_STRING("[]", bodyOf(send(HttpMethod::Get, "/api/groups")).c_str());
  const std::string created =
      bodyOf(send(HttpMethod::Post, "/api/groups", R"({"name":"Heads","fixtures":[4,3]})"), 201);
  TEST_ASSERT_EQUAL_STRING(R"({"id":5,"revision":1,"name":"Heads","fixtures":[4,3]})",
                           created.c_str());
  TEST_ASSERT_EQUAL_STRING(created.c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/groups/5")).c_str());
  const std::string changed = replaced(created, "[4,3]", "[3,4,1]");
  const std::string saved = bodyOf(send(HttpMethod::Put, "/api/groups/5", changed));
  TEST_ASSERT_TRUE(saved.find(R"("revision":2,"name":"Heads","fixtures":[3,4,1])") !=
                   std::string::npos);
  TEST_ASSERT_EQUAL_STRING(("[" + saved + "]").c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/groups")).c_str());
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/state")).find(R"("groups":3)") !=
                   std::string::npos);

  expectError(409, "conflict", send(HttpMethod::Put, "/api/groups/5", changed));
  expectError(400, "unknown_fixture",
              send(HttpMethod::Put, "/api/groups/5", replaced(saved, "[3,4,1]", "[99]")));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/groups/5", replaced(saved, "[3,4,1]", "[3,3]")));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/groups/5", replaced(saved, "\"revision\":2,", "")));
  expectError(400, "invalid_value",
              send(HttpMethod::Post, "/api/groups", R"({"name":"","fixtures":[]})"));
  expectError(415, "json_required", send(HttpMethod::Put, "/api/groups/5", saved, "text/plain"));
  for (size_t length = 0; length < saved.size(); ++length) {
    expectError(400, "invalid_json",
                send(HttpMethod::Put, "/api/groups/5", saved.substr(0, length)));
  }

  bodyOf(send(HttpMethod::Delete, "/api/fixtures/4"));
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/groups/5"))
                       .find(R"("revision":3,"name":"Heads","fixtures":[3,1])") != std::string::npos);
  bodyOf(send(HttpMethod::Delete, "/api/groups/5"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/groups/5"));
  expectError(404, "not_found", send(HttpMethod::Put, "/api/groups/5", saved));
  expectError(404, "not_found", send(HttpMethod::Delete, "/api/groups/5"));
}

// All groups with all fixtures and names that need many characters.
static void test_largest_list_of_groups_fits() {
  for (int i = 5; i <= 64; ++i) {
    bodyOf(send(HttpMethod::Post, "/api/fixtures",
                R"({"name":"F","address":)" + std::to_string(i + 100) +
                    R"(,"footprint":1,"shutterOpen":255,"shutterClosed":0,)" +
                    R"("channels":[{"type":"dimmer","channel":1}]})"),
           201);
  }
  std::string group = R"({"name":")";
  for (size_t i = 0; i < Name::kMaxBytes; ++i) group += "\\\"";
  group += R"(","fixtures":[1)";
  for (int i = 2; i <= 64; ++i) group += "," + std::to_string(i);
  group += "]}";
  for (size_t i = 0; i < kMaxGroups; ++i) bodyOf(send(HttpMethod::Post, "/api/groups", group), 201);
  expectError(409, "full", send(HttpMethod::Post, "/api/groups", group));
  bodyOf(send(HttpMethod::Get, "/api/groups"));
}

static void test_settings_and_simulation() {
  const std::string settings = bodyOf(send(HttpMethod::Get, "/api/settings"));
  const std::string changed = replaced(settings, "\"beats\":32", "\"beats\":8");
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Put, "/api/settings", changed))
                       .find("\"beats\":8") != std::string::npos);
  expectError(409, "conflict", send(HttpMethod::Put, "/api/settings", changed));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/settings", replaced(settings, "\"beats\":32", "\"beats\":0")));

  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Patch, "/api/simulation", R"({"bpm":90,"silence":true})"))
                       .find(R"("simulation":{"bpm":90,"level":1,"silence":true})") !=
                   std::string::npos);
  expectError(400, "invalid_value", send(HttpMethod::Patch, "/api/simulation", R"({"bpm":10})"));
  expectError(400, "invalid_value", send(HttpMethod::Patch, "/api/simulation", R"({"level":"1"})"));
  expectError(400, "unknown_field", send(HttpMethod::Patch, "/api/simulation", R"({"master":1})"));
}

static void test_effects_describe_the_limits() {
  const std::string effects = bodyOf(send(HttpMethod::Get, "/api/effects"));
  TEST_ASSERT_TRUE(effects.find(R"("maxPerScene":8,"maxColors":4)") != std::string::npos);
}

static void test_dmx_event_contains_all_channels() {
  for (uint32_t now = 0; now <= 3000; now += 25) controller->renderFrame(now);
  char buffer[2048];
  JsonWriter json(buffer, sizeof(buffer));
  api->writeDmx(json);
  TEST_ASSERT_TRUE(json.ok());
  TEST_ASSERT_EQUAL_size_t(2 + 1024, json.text().size());
  TEST_ASSERT_TRUE(json.text().substr(0, 3) == "\"ff");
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

static void test_reports_the_dmx_output() {
  const auto expectState = [](DmxState state, const char* text) {
    controller->setDmxState(state);
    controller->renderFrame(0);
    TEST_ASSERT_TRUE(send(HttpMethod::Get, "/api/state").body.find(text) != std::string::npos);
  };
  expectState(DmxState::Simulated, R"("dmx":"simulated")");
  expectState(DmxState::Active, R"("dmx":"active")");
  expectState(DmxState::Failed, R"("dmx":"failed")");
}

static void test_effects_list_all_brightness_effects() {
  const std::string effects = bodyOf(send(HttpMethod::Get, "/api/effects"));
  TEST_ASSERT_TRUE(effects.find(R"("shapes":["sine","triangle","rampUp","rampDown","pulse",)"
                                R"("chase"],"patterns":["forward","bounce","center","alternate",)"
                                R"("fill"],"maxWidth":64)") != std::string::npos);
}

static void test_effects_list_all_movement_shapes() {
  const std::string effects = bodyOf(send(HttpMethod::Get, "/api/effects"));
  TEST_ASSERT_TRUE(effects.find("\"shapes\":[\"circle\",\"line\",\"eight\",\"rectangle\","
                                "\"star\",\"random\",\"points\"]") != std::string::npos);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_state);
  RUN_TEST(test_changes_the_state);
  RUN_TEST(test_rejects_invalid_states);
  RUN_TEST(test_lists_scenes_and_fixtures);
  RUN_TEST(test_unknown_paths_and_methods);
  RUN_TEST(test_scene_life_cycle);
  RUN_TEST(test_fixture_life_cycle);
  RUN_TEST(test_group_life_cycle);
  RUN_TEST(test_largest_list_of_groups_fits);
  RUN_TEST(test_settings_and_simulation);
  RUN_TEST(test_effects_describe_the_limits);
  RUN_TEST(test_dmx_event_contains_all_channels);
  RUN_TEST(test_frame_contains_all_fixtures);
  RUN_TEST(test_reports_the_dmx_output);
  RUN_TEST(test_effects_list_all_movement_shapes);
  RUN_TEST(test_effects_list_all_brightness_effects);
  return UNITY_END();
}

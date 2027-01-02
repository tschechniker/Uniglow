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
  TEST_ASSERT_TRUE(std::string(response.body).find(
                       R"("layers":[[1,1,4,null,null],[2,1,4,null,null],[3,1,4,7,19],[4,1,4,7,19]])") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(json.root()["version"].is(JsonType::String));
  uint32_t format = 0;
  TEST_ASSERT_TRUE(json.root()["format"].get(format));
  TEST_ASSERT_EQUAL_UINT32(kStorageFormat, format);
  bool savesShow = true;
  TEST_ASSERT_TRUE(json.root()["savesShow"].get(savesShow));
  TEST_ASSERT_FALSE(savesShow);  // there is no storage in this test
}

static void test_changes_the_state() {
  const ApiResponse response =
      send(HttpMethod::Patch, "/api/state", R"({"master":0.4,"speed":4,"blackout":true})");
  TEST_ASSERT_EQUAL_UINT16(200, response.status);
  const std::string body(response.body);
  TEST_ASSERT_TRUE(body.find(R"("master":0.4,"speed":4,"blackout":true,"automatic":false,"held":[])") !=
                   std::string::npos);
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
  expectError(400, "unknown_field", patch(R"({"scene":1})"));  // see /api/layers
  expectError(400, "unknown_field", patch(R"({"blackout":true,"other":1})"));
  expectError(400, "invalid_json", patch("[]"));
  expectError(400, "invalid_json", patch(""));
  expectError(400, "invalid_json", patch(R"({"blackout":true)"));
  expectError(400, "invalid_json", patch(R"({"blackout":true,"blackout":false})"));
  expectError(400, "too_complex", patch("{\"master\":" + std::string(20, '[')));
  expectError(413, "too_large", patch(std::string(kMaxJsonBytes + 1, ' ')));
  expectError(415, "json_required",
              send(HttpMethod::Patch, "/api/state", R"({"blackout":true})", "text/plain"));
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revisions.any);
}

static ApiResponse postLayers(const std::string& body) {
  return send(HttpMethod::Post, "/api/layers", body);
}

static std::string layersOf(const ApiResponse& response) {
  const std::string body(response.body);
  TEST_ASSERT_EQUAL_UINT16_MESSAGE(200, response.status, body.c_str());
  const size_t start = body.find("\"layers\":") + 9;
  return body.substr(start, body.find("]]", start) + 2 - start);
}

static void test_starts_and_ends_scenes() {
  TEST_ASSERT_EQUAL_STRING("[[1,1,4,null,null],[2,1,4,null,null],[3,1,4,8,19],[4,1,4,8,19]]",
                           layersOf(postLayers(R"({"scene":8})")).c_str());
  TEST_ASSERT_EQUAL_STRING("[[1,1,4,null,null],[2,1,4,null,null],[3,2,4,8,19],[4,2,4,8,19]]",
                           layersOf(postLayers(R"({"scene":2,"group":2})")).c_str());
  TEST_ASSERT_EQUAL_STRING("[[1,1,0,null,null],[2,1,0,null,null],[3,2,4,8,19],[4,2,4,8,19]]",
                           layersOf(postLayers(R"({"clear":"brightness","group":1})")).c_str());
  TEST_ASSERT_EQUAL_STRING("[[1,1,0,null,null],[2,1,0,null,null],[3,2,4,null,19],[4,2,4,null,19]]",
                           layersOf(postLayers(R"({"clear":"movement"})")).c_str());
  TEST_ASSERT_EQUAL_STRING("[[1,null,0,null,null],[2,null,0,null,null],[3,null,4,null,19],[4,null,4,null,19]]",
                           layersOf(postLayers(R"({"clear":"color"})")).c_str());
  // A scene that controls nothing in the group changes nothing.
  TEST_ASSERT_EQUAL_STRING("[[1,null,0,null,null],[2,null,0,null,null],[3,null,4,null,19],[4,null,4,null,19]]",
                           layersOf(postLayers(R"({"scene":7,"group":1})")).c_str());
}

static void test_automation() {
  const std::string body(
      send(HttpMethod::Patch, "/api/state", R"({"automatic":true,"held":["movement","color"]})").body);
  TEST_ASSERT_TRUE(body.find(R"("automatic":true,"held":["color","movement"])") !=
                   std::string::npos);
  for (const char* bad : {R"({"automatic":"on"})", R"({"held":true})", R"({"held":["sound"]})",
                          R"({"held":["color","color"]})", R"({"held":[null]})"}) {
    expectError(400, "invalid_value", send(HttpMethod::Patch, "/api/state", bad));
  }
  send(HttpMethod::Patch, "/api/state", R"({"held":[]})");
  TEST_ASSERT_TRUE(controller->live().held == PartSet{});

  expectError(400, "unknown_field", send(HttpMethod::Post, "/api/layers/next", R"({"group":1})"));
  expectError(400, "invalid_json", send(HttpMethod::Post, "/api/layers/next"));
  controller->renderFrame(0);
  TEST_ASSERT_EQUAL_UINT32(1, controller->live().layers.get(0, ScenePart::Color));
  TEST_ASSERT_EQUAL_UINT16(200, send(HttpMethod::Post, "/api/layers/next", "{}").status);
  controller->renderFrame(25);
  TEST_ASSERT_EQUAL_UINT32(2, controller->live().layers.get(0, ScenePart::Color));
}

static void test_rejects_invalid_layers() {
  const uint32_t revision = controller->live().revisions.any;
  for (const char* bad :
       {"{}", R"({"group":1})", R"({"scene":1,"clear":"color"})", R"({"scene":1.5})",
        R"({"scene":null})", R"({"scene":[[1]]})", R"({"clear":"sound"})", R"({"clear":0})",
        R"({"clear":"a name that is far too long"})", R"({"scene":1,"group":"1"})"}) {
    expectError(400, "invalid_value", postLayers(bad));
  }
  expectError(404, "not_found", postLayers(R"({"scene":99})"));
  expectError(404, "not_found", postLayers(R"({"scene":0})"));
  expectError(404, "not_found", postLayers(R"({"scene":1,"group":99})"));
  expectError(404, "not_found", postLayers(R"({"clear":"color","group":0})"));
  expectError(400, "unknown_field", postLayers(R"({"scene":1,"fixture":1})"));
  expectError(400, "invalid_json", postLayers(R"({"scene":1)"));
  expectError(405, "method_not_allowed", send(HttpMethod::Get, "/api/layers"));
  expectError(415, "json_required",
              send(HttpMethod::Post, "/api/layers", R"({"scene":1})", "text/plain"));
  TEST_ASSERT_EQUAL_UINT32(revision, controller->live().revisions.any);
}

static void test_lists_scenes_and_fixtures() {
  TEST_ASSERT_EQUAL_size_t(
      0, send(HttpMethod::Get, "/api/scenes")
             .body.find(R"([{"id":1,"name":"Sunset","parts":["color"],"fadeMs":2000,)"
                        R"("fadeBeats":4,"automation":{"enabled":true,"energy":["normal"]},)"
                        R"("groups":[1,2],"fixtures":[]},)"));
  const std::string fixtures(send(HttpMethod::Get, "/api/fixtures").body);
  TEST_ASSERT_TRUE(
      fixtures.find(R"({"id":2,"name":"Spot 2","address":5,"footprint":4,)"
                    R"("panRange":540,"tiltRange":270,"channels":["dimmer","red","green","blue"]})") != std::string::npos);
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
                           "/api/groups/9", "/api/groups/x", "/api/groups/1/duplicate"}) {
    expectError(404, "not_found", send(HttpMethod::Get, path));
  }
  expectError(404, "not_found", send(HttpMethod::Delete, "/api/scenes/99"));
  expectError(404, "not_found", send(HttpMethod::Post, "/api/scenes/99/duplicate", "{}"));
  for (const char* path : {"/api/scenes", "/api/fixtures", "/api/groups", "/api/settings",
                           "/api/layers", "/api/layers/next",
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
  TEST_ASSERT_TRUE(created.find(R"("id":25,"revision":1,"name":"Sunset")") != std::string::npos);
  const std::string copy = bodyOf(send(HttpMethod::Post, "/api/scenes/25/duplicate", "{}"), 201);
  TEST_ASSERT_TRUE(copy.find(R"("id":26,"revision":1,"name":"Sunset 2")") != std::string::npos);
  bodyOf(send(HttpMethod::Delete, "/api/scenes/25"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/scenes/25"));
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
  TEST_ASSERT_TRUE(created.find(R"("id":25,"revision":1)") != std::string::npos);
  const std::string moved = bodyOf(send(HttpMethod::Put, "/api/fixtures/2", at("100")));
  TEST_ASSERT_TRUE(moved.find(R"("revision":2)") != std::string::npos);
  expectError(409, "conflict", send(HttpMethod::Put, "/api/fixtures/2", at("200")));
  bodyOf(send(HttpMethod::Delete, "/api/fixtures/2"));
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/groups/1"))
                       .find(R"("fixtures":[1])") != std::string::npos);
}

static void test_group_life_cycle() {
  for (const char* path : {"/api/groups/1", "/api/groups/2"}) bodyOf(send(HttpMethod::Delete, path));
  TEST_ASSERT_EQUAL_STRING("[]", bodyOf(send(HttpMethod::Get, "/api/groups")).c_str());
  // The scenes do not refer to them any more.
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/scenes/1")).find("\"targets\":[]") !=
                   std::string::npos);
  const std::string created =
      bodyOf(send(HttpMethod::Post, "/api/groups", R"({"name":"Heads","fixtures":[4,3]})"), 201);
  TEST_ASSERT_EQUAL_STRING(R"({"id":25,"revision":1,"name":"Heads","fixtures":[4,3]})",
                           created.c_str());
  TEST_ASSERT_EQUAL_STRING(created.c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/groups/25")).c_str());
  const std::string changed = replaced(created, "[4,3]", "[3,4,1]");
  const std::string saved = bodyOf(send(HttpMethod::Put, "/api/groups/25", changed));
  TEST_ASSERT_TRUE(saved.find(R"("revision":2,"name":"Heads","fixtures":[3,4,1])") !=
                   std::string::npos);
  TEST_ASSERT_EQUAL_STRING(("[" + saved + "]").c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/groups")).c_str());
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/state")).find(R"("groups":5)") !=
                   std::string::npos);

  expectError(409, "conflict", send(HttpMethod::Put, "/api/groups/25", changed));
  expectError(400, "unknown_fixture",
              send(HttpMethod::Put, "/api/groups/25", replaced(saved, "[3,4,1]", "[99]")));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/groups/25", replaced(saved, "[3,4,1]", "[3,3]")));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/groups/25", replaced(saved, "\"revision\":2,", "")));
  expectError(400, "invalid_value",
              send(HttpMethod::Post, "/api/groups", R"({"name":"","fixtures":[]})"));
  expectError(415, "json_required", send(HttpMethod::Put, "/api/groups/25", saved, "text/plain"));
  for (size_t length = 0; length < saved.size(); ++length) {
    expectError(400, "invalid_json",
                send(HttpMethod::Put, "/api/groups/25", saved.substr(0, length)));
  }

  bodyOf(send(HttpMethod::Delete, "/api/fixtures/4"));
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/groups/25"))
                       .find(R"("revision":3,"name":"Heads","fixtures":[3,1])") != std::string::npos);
  bodyOf(send(HttpMethod::Delete, "/api/groups/25"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/groups/25"));
  expectError(404, "not_found", send(HttpMethod::Put, "/api/groups/25", saved));
  expectError(404, "not_found", send(HttpMethod::Delete, "/api/groups/25"));
}

static void test_fixed_channels() {
  const std::string channels =
      R"("channels":[{"type":"dimmer","channel":1},{"type":"fixed","channel":3,"value":128}])";
  const std::string saved = bodyOf(
      send(HttpMethod::Post, "/api/fixtures",
           R"({"name":"Bar","address":510,"footprint":3,"shutterOpen":255,"shutterClosed":0,)" +
               channels + "}"),
      201);
  TEST_ASSERT_TRUE(saved.find(channels) != std::string::npos);
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/fixtures"))
                       .find(R"("footprint":3,"panRange":540,"tiltRange":270,"channels":["dimmer",null,"fixed"]})") !=
                   std::string::npos);
}

static void test_sections() {
  const std::string bar =
      R"({"name":"Bar","address":100,"footprint":4,"shutterOpen":255,"shutterClosed":0,)"
      R"("sections":[{"name":""},{"name":"Ring"}],"channels":[{"type":"dimmer","channel":1},)"
      R"({"type":"red","channel":2,"section":1},{"type":"pan","channel":3,"fine":4,"section":2}]})";
  const std::string saved = bodyOf(send(HttpMethod::Post, "/api/fixtures", bar), 201);
  TEST_ASSERT_TRUE(saved.find(R"("sections":[{"id":25,"name":""},{"id":26,"name":"Ring"}])") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(
      bodyOf(send(HttpMethod::Get, "/api/fixtures"))
          .find(R"("footprint":4,"panRange":540,"tiltRange":270,)"
                R"("channels":["dimmer","red","pan","pan.fine"],"sections":[)"
                R"({"id":25,"name":"","capabilities":["dimmer","red"]},)"
                R"({"id":26,"name":"Ring","capabilities":["pan"]}],)"
                R"("channelSections":[0,1,2,2]})") != std::string::npos);
  // Other parts of the API treat a section like a fixture.
  const std::string state = bodyOf(send(HttpMethod::Get, "/api/state"));
  TEST_ASSERT_TRUE(state.find("[25,") != std::string::npos);
  TEST_ASSERT_TRUE(state.find("[26,") != std::string::npos);
  bodyOf(send(HttpMethod::Post, "/api/groups", R"({"name":"Rings","fixtures":[26]})"), 201);
  expectError(404, "not_found", send(HttpMethod::Get, "/api/fixtures/26"));
  expectError(404, "not_found", send(HttpMethod::Put, "/api/fixtures/26", saved));
  expectError(404, "not_found", send(HttpMethod::Delete, "/api/fixtures/26"));
  bodyOf(send(HttpMethod::Put, "/api/fixtures/25", saved));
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
  for (int i = 2; i <= 64; ++i) group += "," + std::to_string(i > 4 ? i + 20 : i);
  group += "]}";
  for (size_t i = 2; i < kMaxGroups; ++i) bodyOf(send(HttpMethod::Post, "/api/groups", group), 201);
  expectError(409, "full", send(HttpMethod::Post, "/api/groups", group));
  bodyOf(send(HttpMethod::Get, "/api/groups"));
}

static void test_largest_list_of_gobos_fits() {
  std::string gobos;
  for (size_t i = 0; i < kMaxGobos; ++i) {
    gobos += std::string(i > 0 ? "," : "") + R"({"name":")";
    for (size_t k = 0; k < kMaxGoboNameBytes - 2; ++k) gobos += "\\\"";
    gobos += std::to_string(10 + i) + R"(","value":255})";
  }
  for (uint32_t id = 1; id <= 4; ++id) {
    bodyOf(send(HttpMethod::Delete, ("/api/fixtures/" + std::to_string(id)).c_str()));
  }
  for (int i = 0; i < 64; ++i) {
    bodyOf(send(HttpMethod::Post, "/api/fixtures",
                R"({"name":"F","address":)" + std::to_string(i + 1) +
                    R"(,"footprint":1,"shutterOpen":255,"shutterClosed":0,"gobos":[)" + gobos +
                    R"(],"channels":[{"type":"gobo","channel":1}]})"),
           201);
  }
  const std::string list = bodyOf(send(HttpMethod::Get, "/api/gobos"));
  TEST_ASSERT_TRUE(list.substr(0, 27) == R"([{"fixture":25,"gobos":[["\)");
  expectError(405, "method_not_allowed", send(HttpMethod::Post, "/api/gobos", "{}"));
}

// All scenes with all fixtures, and the live state of a full show.
static void test_largest_answers_fit() {
  std::string scene = R"({"name":")";
  for (size_t i = 0; i < Name::kMaxBytes; ++i) scene += "\\\"";
  scene += R"(","parts":["color","brightness","movement"],"fadeMs":60000,"fadeBeats":64,)"
           R"("gradients":[],"movements":[],"dimmers":[],"targets":[)";
  for (uint32_t i = 1; i <= 64; ++i) {
    uint32_t id = i;
    if (i > 4) {
      id = i + 20;
      bodyOf(send(HttpMethod::Post, "/api/fixtures",
                  R"({"name":"F","address":)" + std::to_string(i + 100) +
                      R"(,"footprint":1,"shutterOpen":255,"shutterClosed":0,)" +
                      R"("channels":[{"type":"dimmer","channel":1}]})"),
             201);
    }
    if (i > 1) scene += ',';
    scene += R"({"fixture":)" + std::to_string(id) +
             R"(,"base":{"dimmer":0.12345},"gradient":null,"gradientOffset":0,"movement":null,)"
             R"("movementOffset":0,"dimmer":null,"dimmerOffset":0})";
  }
  scene += "]}";
  for (size_t i = 24; i < kMaxScenes; ++i) bodyOf(send(HttpMethod::Post, "/api/scenes", scene), 201);
  expectError(409, "full", send(HttpMethod::Post, "/api/scenes", scene));
  bodyOf(send(HttpMethod::Get, "/api/scenes"));
  bodyOf(postLayers(R"({"scene":100})"));
  for (uint32_t now = 0; now < 5000; now += 25) controller->renderFrame(now);
  // The server sends these three together.
  static char buffer[3][16 * 1024];
  JsonWriter state(buffer[0], sizeof(buffer[0]));
  JsonWriter frame(buffer[1], sizeof(buffer[1]));
  JsonWriter dmx(buffer[2], sizeof(buffer[2]));
  api->writeState(state);
  api->writeFrame(frame);
  api->writeDmx(dmx);
  TEST_ASSERT_TRUE(state.ok() && frame.ok() && dmx.ok());
  TEST_ASSERT_LESS_THAN_size_t(12 * 1024,
                               state.text().size() + frame.text().size() + dmx.text().size());
}

static void test_settings_and_simulation() {
  const std::string settings = bodyOf(send(HttpMethod::Get, "/api/settings"));
  const std::string changed = replaced(settings, "\"smoothingMs\":1000", "\"smoothingMs\":800");
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Put, "/api/settings", changed))
                       .find("\"smoothingMs\":800") != std::string::npos);
  expectError(409, "conflict", send(HttpMethod::Put, "/api/settings", changed));
  expectError(400, "invalid_value",
              send(HttpMethod::Put, "/api/settings", replaced(settings, "\"smoothingMs\":1000", "\"smoothingMs\":0")));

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
  TEST_ASSERT_TRUE(effects.find(R"("spreads":["same","row","center","alternate","random"])") !=
                   std::string::npos);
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
  TEST_ASSERT_EQUAL_size_t(1 + kCapabilityCount - kBeamCount, first.size());
  uint32_t dimmer = 0;
  TEST_ASSERT_TRUE(first.first().next().get(dimmer));
  TEST_ASSERT_EQUAL_UINT32(255, dimmer);
}

static void test_frame_contains_the_energy_level() {
  uint32_t now = 0;
  const auto expectLevel = [&](const char* change, const char* level) {
    bodyOf(send(HttpMethod::Patch, "/api/simulation", change));
    for (int i = 0; i < 400; ++i) controller->renderFrame(now += 25);
    char buffer[2048];
    JsonWriter json(buffer, sizeof(buffer));
    api->writeFrame(json);
    TEST_ASSERT_TRUE_MESSAGE(json.text().find("\"energyLevel\":" + std::string(level)) !=
                                 std::string::npos, level);
  };
  expectLevel(R"({"level":0.1})", "\"calm\"");
  expectLevel(R"({"level":0.5})", "\"normal\"");
  expectLevel(R"({"level":1})", "\"strong\"");
  expectLevel(R"({"silence":true})", "null");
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
  TEST_ASSERT_TRUE(
      effects.find(R"("type":"beam","list":"beams","maxPerScene":8,"functions":["gobo","zoom",)"
                   R"("focus","iris","frost","goboRotation","prism","prismRotation"],"shapes":)"
                   R"(["sine","triangle","rampUp","rampDown"],"orders":["forward","bounce",)"
                   R"("random"],"minGobos":2,"maxGobos":8)") != std::string::npos);
}

static void test_effects_list_all_movement_shapes() {
  const std::string effects = bodyOf(send(HttpMethod::Get, "/api/effects"));
  TEST_ASSERT_TRUE(effects.find("\"shapes\":[\"circle\",\"line\",\"eight\",\"rectangle\","
                                "\"star\",\"random\",\"points\"]") != std::string::npos);
  TEST_ASSERT_TRUE(effects.find(R"("centerPan":[-180,180],"centerTilt":[0,135],"size":[0,60])") != std::string::npos);
}

class OneAudioSource : public AudioSources {
 public:
  bool isAvailable() const override { return true; }
  bool get(size_t index, AudioSource& source) const override {
    if (index > 0) return false;
    source.id.set("line");
    source.name.set("Line \"in\"");
    source.kind = AudioSourceKind::Input;
    return true;
  }
  void select(std::string_view) override {}
  AudioState state() const override { return AudioState::Running; }
  uint32_t revision() const override { return 7; }
  void read(AudioFeatures&) const override {}
};

static void test_audio_sources() {
  const char* const path = "/api/audio/source";
  TEST_ASSERT_EQUAL_STRING(R"({"service":"none","revision":0,"sources":[]})",
                           bodyOf(send(HttpMethod::Get, "/api/audio/sources")).c_str());
  expectError(404, "not_found", send(HttpMethod::Put, path, R"({"id":"line"})"));

  OneAudioSource sources;
  controller->setAudioSources(sources);
  const std::string line = R"({"id":"line","name":"Line \"in\"","kind":"input"})";
  TEST_ASSERT_EQUAL_STRING((R"({"service":"running","revision":7,"sources":[)" + line + "]}").c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/audio/sources")).c_str());
  send(HttpMethod::Put, path, R"({"id":"line"})");
  controller->renderFrame(0);
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Get, "/api/state"))
                       .find(R"("audio":{"state":"running","sourcesRevision":7,"source":)" + line) !=
                   std::string::npos);

  for (const char* body : {"{}", R"({"id":""})", R"({"id":1})"}) {
    expectError(400, "invalid_value", send(HttpMethod::Put, path, body));
  }
  expectError(400, "invalid_value",
              send(HttpMethod::Put, path, R"({"id":")" + std::string(129, 'a') + R"("})"));
  expectError(400, "unknown_field", send(HttpMethod::Put, path, R"({"id":null,"x":1})"));
  expectError(404, "not_found", send(HttpMethod::Put, path, R"({"id":"other"})"));
  expectError(405, "method_not_allowed", send(HttpMethod::Get, path));
  expectError(405, "method_not_allowed", send(HttpMethod::Post, "/api/audio/sources", "{}"));
  TEST_ASSERT_TRUE(controller->live().audioSource.id.view() == "line");
  TEST_ASSERT_TRUE(bodyOf(send(HttpMethod::Put, path, R"({"id":null})")).find("\"source\":null") !=
                   std::string::npos);
}

static void test_switch_life_cycle() {
  TEST_ASSERT_EQUAL_STRING("[]", bodyOf(send(HttpMethod::Get, "/api/switches")).c_str());
  bodyOf(send(HttpMethod::Post, "/api/fixtures",
              R"({"name":"Fog","address":512,"footprint":1,"shutterOpen":255,"shutterClosed":0,)"
              R"("channels":[]})"),
         201);
  const std::string content =
      R"("name":"Fog","mode":"momentary","channels":[{"fixture":25,"channel":1,"value":200}]})";
  const std::string fog = "{" + content;
  const std::string saved = R"({"id":26,"revision":1,)" + content;
  TEST_ASSERT_EQUAL_STRING(saved.c_str(),
                           bodyOf(send(HttpMethod::Post, "/api/switches", fog), 201).c_str());
  TEST_ASSERT_EQUAL_STRING(("[" + saved + "]").c_str(),
                           bodyOf(send(HttpMethod::Get, "/api/switches")).c_str());
  expectError(400, "invalid_value", send(HttpMethod::Post, "/api/switches", R"({"name":"Fog"})"));
  expectError(400, "invalid_value", send(HttpMethod::Post, "/api/switches",
                                         replaced(fog, "\"channel\":1", "\"channel\":2")));
  expectError(400, "unknown_fixture", send(HttpMethod::Post, "/api/switches",
                                           replaced(fog, "\"fixture\":25", "\"fixture\":24")));
  expectError(400, "invalid_value", send(HttpMethod::Put, "/api/switches/26", fog));
  expectError(404, "not_found", send(HttpMethod::Put, "/api/switches/1", fog));
  bodyOf(send(HttpMethod::Put, "/api/switches/26", saved));
  expectError(409, "conflict", send(HttpMethod::Put, "/api/switches/26", saved));

  const auto operate = [](const char* body) {
    return send(HttpMethod::Put, "/api/switches/26/state", body);
  };
  const auto isOn = [](const ApiResponse& response) {
    return bodyOf(response).find("\"switchesOn\":[26]") != std::string::npos;
  };
  TEST_ASSERT_FALSE(isOn(operate(R"({"state":"hold"})")));
  TEST_ASSERT_TRUE(isOn(operate(R"({"state":"on"})")));
  TEST_ASSERT_TRUE(isOn(operate(R"({"state":"hold"})")));
  TEST_ASSERT_EQUAL_UINT8(200, controller->renderFrame(0).get(511));
  TEST_ASSERT_FALSE(isOn(operate(R"({"state":"off"})")));
  for (const char* bad : {"{}", R"({"state":true})", R"({"state":"toggle"})",
                          R"({"state":"far too long"})"}) {
    expectError(400, "invalid_value", operate(bad));
  }
  expectError(400, "unknown_field", operate(R"({"state":"on","other":1})"));
  expectError(405, "method_not_allowed", send(HttpMethod::Get, "/api/switches/26/state"));
  expectError(404, "not_found", send(HttpMethod::Put, "/api/switches/1/state", R"({"state":"on"})"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/switches/26/other"));

  bodyOf(send(HttpMethod::Delete, "/api/switches/26"));
  expectError(404, "not_found", send(HttpMethod::Get, "/api/switches/26"));
  for (size_t i = 0; i < kMaxSwitches; ++i) bodyOf(send(HttpMethod::Post, "/api/switches", fog), 201);
  expectError(409, "full", send(HttpMethod::Post, "/api/switches", fog));
}

// An import checks a whole show before it changes anything.
static void test_checks_entries_without_saving() {
  const auto check = [](const char* list, const std::string& body) {
    return send(HttpMethod::Post, (std::string("/api/check/") + list).c_str(), body);
  };
  const auto read = [](const char* path) {
    return std::string(send(HttpMethod::Get, path).body);
  };
  const LiveState before = controller->live();
  const size_t scenes = controller->show().sceneCount;

  // What the API writes is valid, also if its channels are in use.
  for (const char* path : {"fixtures/1", "groups/1", "scenes/4", "scenes/7"}) {
    const std::string body = read((std::string("/api/") + path).c_str());
    const std::string list = std::string(path).substr(0, std::string(path).find('/'));
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(200, check(list.c_str(), body).status, path);
  }
  TEST_ASSERT_EQUAL_UINT16(200, check("settings", read("/api/settings")).status);
  TEST_ASSERT_EQUAL_UINT16(200, check("switches", R"({"name":"Fog","mode":"momentary",
      "channels":[{"fixture":999,"channel":1,"value":255}]})").status);
  TEST_ASSERT_EQUAL_UINT16(200, check("groups", R"({"name":"New","fixtures":[998,999]})").status);

  expectError(400, "invalid_value", check("fixtures", R"({"name":""})"));
  expectError(400, "invalid_value", check("groups", R"({"name":"New","fixtures":["1"]})"));
  expectError(400, "invalid_value", check("scenes", R"({"name":"New"})"));
  expectError(400, "invalid_value", check("switches", R"({"name":"Fog","mode":"other"})"));
  expectError(400, "invalid_value", check("settings", R"({"maxFlashHz":30,"tempoSpeed":{}})"));
  expectError(400, "unknown_field", check("groups", R"({"name":"New","fixtures":[],"x":1})"));
  expectError(400, "invalid_json", check("groups", R"({"name":"New","fixt)"));
  expectError(404, "not_found", check("state", "{}"));
  expectError(404, "not_found", check("", "{}"));
  expectError(405, "method_not_allowed", send(HttpMethod::Get, "/api/check/groups"));
  expectError(415, "json_required",
              send(HttpMethod::Post, "/api/check/groups", "{}", "text/plain"));

  TEST_ASSERT_EQUAL_UINT32(before.revisions.any, controller->live().revisions.any);
  TEST_ASSERT_EQUAL_UINT32(scenes, controller->show().sceneCount);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_state);
  RUN_TEST(test_changes_the_state);
  RUN_TEST(test_rejects_invalid_states);
  RUN_TEST(test_starts_and_ends_scenes);
  RUN_TEST(test_rejects_invalid_layers);
  RUN_TEST(test_automation);
  RUN_TEST(test_lists_scenes_and_fixtures);
  RUN_TEST(test_fixed_channels);
  RUN_TEST(test_sections);
  RUN_TEST(test_unknown_paths_and_methods);
  RUN_TEST(test_scene_life_cycle);
  RUN_TEST(test_fixture_life_cycle);
  RUN_TEST(test_group_life_cycle);
  RUN_TEST(test_largest_list_of_groups_fits);
  RUN_TEST(test_largest_list_of_gobos_fits);
  RUN_TEST(test_largest_answers_fit);
  RUN_TEST(test_settings_and_simulation);
  RUN_TEST(test_audio_sources);
  RUN_TEST(test_effects_describe_the_limits);
  RUN_TEST(test_dmx_event_contains_all_channels);
  RUN_TEST(test_frame_contains_all_fixtures);
  RUN_TEST(test_frame_contains_the_energy_level);
  RUN_TEST(test_reports_the_dmx_output);
  RUN_TEST(test_effects_list_all_movement_shapes);
  RUN_TEST(test_effects_list_all_brightness_effects);
  RUN_TEST(test_switch_life_cycle);
  RUN_TEST(test_checks_entries_without_saving);
  return UNITY_END();
}

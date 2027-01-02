// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/api.h"

#include <cmath>

#include "uniglow/version.h"

namespace uniglow {

namespace {

constexpr uint16_t kOk = 200;
constexpr uint16_t kCreated = 201;

// Reads an optional number. Returns false if it is present but not usable.
bool readOptional(const JsonValue& value, std::optional<float>& result) {
  if (!value.exists()) return true;
  double number = 0.0;
  if (!value.get(number)) return false;
  result = static_cast<float>(number);
  return true;
}

bool readOptional(const JsonValue& value, std::optional<bool>& result) {
  if (!value.exists()) return true;
  bool flag = false;
  if (!value.get(flag)) return false;
  result = flag;
  return true;
}

// Splits "/api/scenes/12/duplicate" behind the prefix "/api/scenes/" into the
// id and the rest.
bool readId(std::string_view path, std::string_view prefix, uint32_t& id, std::string_view& rest) {
  if (path.substr(0, prefix.size()) != prefix) return false;
  path.remove_prefix(prefix.size());
  size_t digits = 0;
  id = 0;
  while (digits < path.size() && path[digits] >= '0' && path[digits] <= '9') {
    if (digits >= 9) return false;
    id = id * 10 + static_cast<uint32_t>(path[digits++] - '0');
  }
  rest = path.substr(digits);
  return digits > 0 && id > 0;
}

// Writes what a channel does, for example "pan", "pan.fine" or "fixed", or null.
void writeChannelFunction(JsonWriter& json, const FixtureProfile& profile, size_t channel) {
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    const ChannelMapping& mapping = profile.mappings[i];
    const std::string_view name = channelName(mapping);
    if (mapping.offset == channel) {
      json.value(name);
      return;
    }
    if (mapping.fineOffset >= 0 && static_cast<size_t>(mapping.fineOffset) == channel) {
      constexpr std::string_view kFine = ".fine";
      std::array<char, 24> text{};
      const size_t length = name.copy(text.data(), text.size() - kFine.size());
      kFine.copy(text.data() + length, kFine.size());
      json.value(std::string_view(text.data(), length + kFine.size()));
      return;
    }
  }
  for (size_t i = 0; i < profile.fixedCount; ++i) {
    if (profile.fixedChannels[i].offset == channel) {
      json.value("fixed");
      return;
    }
  }
  json.null();
}

// The id of a section other than the first one is not the id of a fixture.
size_t findWholeFixture(const Show& show, uint32_t id) {
  const size_t index = show.findFixture(id);
  return index != Show::kNotFound && show.patch.isFixture(index) ? index : Show::kNotFound;
}

// The sections with their capabilities and, for each channel, the number of its
// section or 0 if it belongs to none.
void writeSections(JsonWriter& json, const Show& show, size_t fixture) {
  const FixtureProfile& profile = show.patch.profile(fixture);
  json.key("sections").beginArray();
  for (size_t i = 0; i < profile.sectionCount; ++i) {
    const size_t section = show.patch.section(fixture, i);
    json.beginObject()
        .member("id", show.fixtures[section].id)
        .member("name", show.fixtures[section].section.view())
        .key("capabilities")
        .beginArray();
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      if (show.patch.capabilities(section).has(capability)) json.value(capabilityName(capability));
    }
    json.endArray().endObject();
  }
  json.endArray().key("channelSections").beginArray();
  for (size_t channel = 0; channel < profile.footprint; ++channel) {
    uint32_t number = 0;
    for (size_t i = 0; i < profile.mappingCount; ++i) {
      const ChannelMapping& mapping = profile.mappings[i];
      const bool isFine =
          mapping.fineOffset >= 0 && static_cast<size_t>(mapping.fineOffset) == channel;
      if (mapping.section != ChannelMapping::kShared && (mapping.offset == channel || isFine)) {
        number = mapping.section + 1U;
      }
    }
    json.value(number);
  }
  json.endArray();
}

float percent(float value) { return std::round(value * 100.0F) / 100.0F; }

std::string_view storageName(StorageState state) {
  switch (state) {
    case StorageState::None:
      return "none";
    case StorageState::Ok:
      return "ok";
    case StorageState::Unreadable:
      return "unreadable";
    case StorageState::Older:
      return "older";
    case StorageState::Newer:
      break;
  }
  return "newer";
}

std::string_view dmxName(DmxState state) {
  switch (state) {
    case DmxState::Simulated:
      return "simulated";
    case DmxState::Active:
      return "active";
    case DmxState::Failed:
      break;
  }
  return "failed";
}

std::string_view audioName(AudioState state) {
  switch (state) {
    case AudioState::Simulated:
      return "simulated";
    case AudioState::Connecting:
      return "connecting";
    case AudioState::Running:
      return "running";
    case AudioState::Missing:
      return "missing";
    case AudioState::Unavailable:
      return "unavailable";
    case AudioState::Failed:
      break;
  }
  return "failed";
}

}  // namespace

// --- Responses ---

ApiResponse Api::error(uint16_t status, std::string_view code, std::string_view field) {
  JsonWriter json = writer();
  json.beginObject().key("error").beginObject().member("code", code);
  if (!field.empty()) json.member("field", field);
  json.endObject().endObject();
  return {status, json.text()};
}

ApiResponse Api::editError(EditResult result) {
  switch (result) {
    case EditResult::NotFound:
      return error(404, "not_found");
    case EditResult::Conflict:
      return error(409, "conflict");
    case EditResult::Full:
      return error(409, "full");
    case EditResult::Overlap:
      return error(409, "overlap", "address");
    case EditResult::OutOfRange:
      return error(400, "out_of_range", "address");
    case EditResult::TooLarge:
      return error(413, "too_large");
    case EditResult::StorageFailed:
      return error(507, "storage_failed");
    case EditResult::Invalid:
    case EditResult::Ok:
      break;
  }
  return error(400, "invalid_value");
}

ApiResponse Api::finish(const JsonWriter& json, uint16_t status) {
  if (!json.ok()) return error(500, "response_too_large");
  return {status, json.text()};
}

ApiResponse Api::done() {
  JsonWriter json = writer();
  json.beginObject().endObject();
  return finish(json);
}

// Fills document_ with a JSON object. Otherwise returns false and the answer.
bool Api::parseBody(const HttpRequest& request, std::string_view body, ApiResponse& problem) {
  // Browsers ask the server before another site may send this type.
  if (!isJsonContentType(request.contentType)) {
    problem = error(415, "json_required");
    return false;
  }
  const JsonError result = document_.parse(body);
  if (result == JsonError::TooLarge) {
    problem = error(413, "too_large");
  } else if (result == JsonError::TooDeep || result == JsonError::TooComplex) {
    problem = error(400, "too_complex");
  } else if (result != JsonError::None || !document_.root().is(JsonType::Object)) {
    problem = error(400, "invalid_json");
  } else {
    return true;
  }
  return false;
}

// --- Routing ---

ApiResponse Api::handle(const HttpRequest& request, std::string_view body) {
  const std::string_view path = request.path;
  if (path == "/api/state") return handleState(request, body);
  if (path == "/api/layers") return handleLayers(request, body);
  if (path == "/api/layers/next") return handleNextLook(request, body);
  if (path == "/api/simulation") return handleSimulation(request, body);
  if (path == "/api/audio/source") return handleAudioSource(request, body);
  if (path == "/api/audio/sources") return handleAudioSources(request);
  if (path == "/api/settings") return handleSettings(request, body);
  if (path == "/api/scenes") return handleScenes(request, body);
  if (path == "/api/fixtures") return handleFixtures(request, body);
  if (path == "/api/gobos") return handleGobos(request);
  if (path == "/api/groups") return handleGroups(request, body);
  if (path == "/api/switches") return handleSwitches(request, body);
  if (path == "/api/effects") {
    return request.method == HttpMethod::Get ? showEffects() : error(405, "method_not_allowed");
  }

  constexpr std::string_view kCheck = "/api/check/";
  if (path.substr(0, kCheck.size()) == kCheck) {
    return handleCheck(request, body, path.substr(kCheck.size()));
  }

  uint32_t id = 0;
  std::string_view rest;
  if (readId(path, "/api/fixtures/", id, rest) && rest.empty()) {
    return handleFixture(request, body, id);
  }
  if (readId(path, "/api/groups/", id, rest) && rest.empty()) {
    return handleGroup(request, body, id);
  }
  if (readId(path, "/api/switches/", id, rest)) {
    if (rest.empty()) return handleSwitch(request, body, id);
    if (rest == "/state") return handleSwitchState(request, body, id);
  }
  if (readId(path, "/api/scenes/", id, rest)) {
    if (rest.empty()) return handleScene(request, body, id);
    if (rest == "/duplicate") {
      if (request.method != HttpMethod::Post) return error(405, "method_not_allowed");
      ApiResponse problem;
      if (!parseBody(request, body, problem)) return problem;
      const EditResult result = controller_.duplicateScene(id);
      return result == EditResult::Ok ? showScene(id, kCreated) : editError(result);
    }
  }
  return error(404, "not_found");
}

// --- State and simulation ---

ApiResponse Api::showState() {
  JsonWriter json = writer();
  writeState(json);
  return finish(json);
}

ApiResponse Api::handleState(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Get) return showState();
  if (request.method != HttpMethod::Patch) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;

  const JsonValue root = document_.root();
  if (!hasOnlyMembers(root, {"master", "speed", "blackout", "automatic", "held"})) {
    return error(400, "unknown_field");
  }
  LiveChange change;
  if (!readOptional(root["master"], change.master)) return error(400, "invalid_value", "master");
  if (!readOptional(root["speed"], change.speed)) return error(400, "invalid_value", "speed");
  if (!readOptional(root["blackout"], change.blackout)) {
    return error(400, "invalid_value", "blackout");
  }
  if (!readOptional(root["automatic"], change.automatic)) {
    return error(400, "invalid_value", "automatic");
  }
  if (root["held"].exists()) {
    change.held.emplace();
    if (!readParts(root["held"], *change.held)) return error(400, "invalid_value", "held");
  }
  if (!controller_.change(change)) return error(400, "invalid_value");
  return showState();
}

// Starts a scene or ends all scenes for one part, everywhere or in one group.
ApiResponse Api::handleLayers(const HttpRequest& request, std::string_view body) {
  if (request.method != HttpMethod::Post) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;

  const JsonValue root = document_.root();
  if (!hasOnlyMembers(root, {"scene", "clear", "group"})) return error(400, "unknown_field");
  const JsonValue scene = root["scene"];
  const JsonValue clear = root["clear"];
  uint32_t group = 0;
  if (root["group"].exists()) {
    if (!root["group"].get(group)) return error(400, "invalid_value", "group");
    if (controller_.show().findGroup(group) == Show::kNotFound) {
      return error(404, "not_found", "group");
    }
  }
  if (scene.exists() == clear.exists()) return error(400, "invalid_value", "scene");
  if (scene.exists()) {
    uint32_t id = 0;
    if (!scene.get(id)) return error(400, "invalid_value", "scene");
    if (controller_.startScene(id, group) != EditResult::Ok) return error(404, "not_found", "scene");
  } else {
    ScenePart part = ScenePart::Color;
    if (!readScenePart(clear, part)) return error(400, "invalid_value", "clear");
    controller_.clearPart(part, group);
  }
  return showState();
}

// The new scenes appear with one of the next state events.
ApiResponse Api::handleNextLook(const HttpRequest& request, std::string_view body) {
  if (request.method != HttpMethod::Post) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;
  if (!hasOnlyMembers(document_.root(), {})) return error(400, "unknown_field");
  controller_.requestNextLook();
  return done();
}

ApiResponse Api::handleSimulation(const HttpRequest& request, std::string_view body) {
  if (request.method != HttpMethod::Patch) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;

  const JsonValue root = document_.root();
  if (!hasOnlyMembers(root, {"bpm", "level", "silence"})) return error(400, "unknown_field");
  LiveChange change;
  if (!readOptional(root["bpm"], change.bpm)) return error(400, "invalid_value", "bpm");
  if (!readOptional(root["level"], change.level)) return error(400, "invalid_value", "level");
  if (!readOptional(root["silence"], change.silence)) {
    return error(400, "invalid_value", "silence");
  }
  if (!controller_.change(change)) return error(400, "invalid_value");
  return showState();
}

// The service is "none" if this platform cannot listen to music at all.
ApiResponse Api::handleAudioSources(const HttpRequest& request) {
  if (request.method != HttpMethod::Get) return error(405, "method_not_allowed");
  const AudioSources* const sources = controller_.audioSources();
  const char* service = "none";
  if (sources) service = sources->isAvailable() ? "running" : "unavailable";
  JsonWriter json = writer();
  json.beginObject()
      .member("service", service)
      .member("revision", sources ? sources->revision() : 0U)
      .key("sources")
      .beginArray();
  AudioSource source;
  for (size_t i = 0; sources && sources->get(i, source); ++i) writeAudioSource(json, source);
  json.endArray().endObject();
  return finish(json);
}

// Chooses a source by its id, or the simulation with null.
ApiResponse Api::handleAudioSource(const HttpRequest& request, std::string_view body) {
  if (request.method != HttpMethod::Put) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;

  const JsonValue root = document_.root();
  if (!hasOnlyMembers(root, {"id"})) return error(400, "unknown_field");
  std::array<char, AudioText::kMaxBytes> buffer{};
  std::string_view id;
  if (!root["id"].is(JsonType::Null) &&
      (!root["id"].getText(buffer.data(), buffer.size(), id) || id.empty())) {
    return error(400, "invalid_value", "id");
  }
  if (controller_.selectAudioSource(id) != EditResult::Ok) return error(404, "not_found", "id");
  return showState();
}

ApiResponse Api::handleSettings(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Put) {
    ApiResponse failed;
    if (!parseBody(request, body, failed)) return failed;
    const JsonValue root = document_.root();
    uint32_t revision = 0;
    EngineConfig config;
    JsonProblem problem;
    if (!readSettings(root, config, problem)) return error(400, problem.code, problem.field);
    if (!root["revision"].get(revision)) return error(400, "invalid_value", "revision");
    const EditResult result = controller_.saveSettings(revision, config);
    if (result != EditResult::Ok) return editError(result);
  } else if (request.method != HttpMethod::Get) {
    return error(405, "method_not_allowed");
  }
  JsonWriter json = writer();
  writeSettings(json, controller_.show().config, controller_.live().revisions.settings);
  return finish(json);
}

// Checks an entry of a list, or the settings, without saving it. An import uses
// this to find problems before it changes the show. Fixtures and groups that the
// entry refers to do not have to exist yet, so they are not checked.
ApiResponse Api::handleCheck(const HttpRequest& request, std::string_view body,
                             std::string_view list) {
  const bool isSettings = list == "settings";
  if (!isSettings && list != "fixtures" && list != "groups" && list != "scenes" &&
      list != "switches") {
    return error(404, "not_found");
  }
  if (request.method != HttpMethod::Post) return error(405, "method_not_allowed");
  ApiResponse failed;
  if (!parseBody(request, body, failed)) return failed;

  const JsonValue root = document_.root();
  const Show& show = controller_.show();
  JsonProblem problem;
  bool isValid = false;
  if (isSettings) {
    EngineConfig config;
    isValid = readSettings(root, config, problem);
  } else if (list == "fixtures") {
    isValid = readFixture(root, fixtureDraft_, problem);
  } else if (list == "groups") {
    FixtureGroup group;
    isValid = readGroup(root, show, true, group, problem);
  } else if (list == "scenes") {
    isValid = readScene(root, show, true, sceneDraft_, problem);
  } else {
    ShowSwitch entry;
    isValid = readSwitch(root, show, true, entry, problem);
  }
  return isValid ? done() : error(400, problem.code, problem.field);
}

// --- Scenes ---

ApiResponse Api::handleScenes(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Get) return listScenes();
  if (request.method == HttpMethod::Post) return saveScene(request, body, 0);
  return error(405, "method_not_allowed");
}

ApiResponse Api::handleScene(const HttpRequest& request, std::string_view body, uint32_t id) {
  if (request.method == HttpMethod::Get) return showScene(id);
  if (request.method == HttpMethod::Put) return saveScene(request, body, id);
  if (request.method != HttpMethod::Delete) return error(405, "method_not_allowed");
  const EditResult result = controller_.deleteScene(id);
  return result == EditResult::Ok ? done() : editError(result);
}

ApiResponse Api::saveScene(const HttpRequest& request, std::string_view body, uint32_t id) {
  ApiResponse failed;
  if (!parseBody(request, body, failed)) return failed;
  const JsonValue root = document_.root();
  JsonProblem problem;
  if (id != 0 && controller_.show().findScene(id) == Show::kNotFound) {
    return error(404, "not_found");
  }
  if (!readScene(root, controller_.show(), false, sceneDraft_, problem)) {
    return error(400, problem.code, problem.field);
  }
  uint32_t revision = 0;
  const bool isNew = id == 0;
  if (!isNew && !root["revision"].get(revision)) return error(400, "invalid_value", "revision");
  const EditResult result = controller_.saveScene(id, revision, sceneDraft_);
  if (result != EditResult::Ok) return editError(result);
  return showScene(id, isNew ? kCreated : kOk);
}

ApiResponse Api::showScene(uint32_t id, uint16_t status) {
  const Show& show = controller_.show();
  const size_t index = show.findScene(id);
  if (index == Show::kNotFound) return error(404, "not_found");
  JsonWriter json = writer();
  writeScene(json, show.sceneInfo[index], show.scenes[index]);
  return finish(json, status);
}

ApiResponse Api::listScenes() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.sceneCount; ++i) {
    const Scene& scene = show.scenes[i];
    json.beginObject()
        .member("id", show.sceneInfo[i].id)
        .member("name", scene.name.view());
    writeParts(json.key("parts"), scene.parts);
    json.member("fadeMs", scene.fadeMs).member("fadeBeats", uint32_t{scene.fadeBeats});
    writeAutomation(json, scene.automation);
    for (const bool isGroup : {true, false}) {
      json.key(isGroup ? "groups" : "fixtures").beginArray();
      for (size_t k = 0; k < scene.targetCount; ++k) {
        if (scene.targets[k].isGroup == isGroup) json.value(scene.targets[k].id);
      }
      json.endArray();
    }
    json.endObject();
  }
  json.endArray();
  return finish(json);
}

// Describes what the scene editor can offer.
ApiResponse Api::showEffects() {
  const auto range = [](JsonWriter& json, std::string_view name, float low, float high) {
    json.key(name).beginArray().value(low).value(high).endArray();
  };
  const auto spreads = [](JsonWriter& json) {
    json.key("spreads").beginArray();
    for (size_t i = 0; i < kSpreadCount; ++i) json.value(spreadName(static_cast<Spread>(i)));
    json.endArray();
  };
  JsonWriter json = writer();
  json.beginArray();
  json.beginObject()
      .member("type", "gradient")
      .member("list", "gradients")
      .member("maxPerScene", static_cast<uint32_t>(kMaxSceneEffects))
      .member("maxColors", static_cast<uint32_t>(kMaxGradientColors));
  range(json, "cyclesPerSecond", -5.0F, 5.0F);
  spreads(json);
  json.endObject();
  json.beginObject()
      .member("type", "movement")
      .member("list", "movements")
      .member("maxPerScene", static_cast<uint32_t>(kMaxSceneEffects));
  json.key("shapes").beginArray();
  for (size_t i = 0; i < kMovementShapeCount; ++i) {
    json.value(movementShapeName(static_cast<MovementShape>(i)));
  }
  json.endArray()
      .member("minPoints", static_cast<uint32_t>(kMinMovementPoints))
      .member("maxPoints", static_cast<uint32_t>(kMaxMovementPoints));
  range(json, "hold", 0.0F, 0.9F);
  range(json, "centerPan", -Movement::kMaxPan, Movement::kMaxPan);
  range(json, "centerTilt", 0.0F, Movement::kMaxTilt);
  range(json, "size", 0.0F, Movement::kMaxSize);
  range(json, "cyclesPerSecond", -5.0F, 5.0F);
  spreads(json);
  json.endObject();
  json.beginObject()
      .member("type", "dimmer")
      .member("list", "dimmers")
      .member("maxPerScene", static_cast<uint32_t>(kMaxSceneEffects));
  json.key("shapes").beginArray();
  for (size_t i = 0; i < kDimmerShapeCount; ++i) {
    json.value(dimmerShapeName(static_cast<DimmerShape>(i)));
  }
  json.endArray().key("patterns").beginArray();
  for (size_t i = 0; i < kChasePatternCount; ++i) {
    json.value(chasePatternName(static_cast<ChasePattern>(i)));
  }
  json.endArray().member("maxWidth", static_cast<uint32_t>(kMaxFixtures));
  range(json, "hold", 0.0F, 0.9F);
  range(json, "cyclesPerSecond", -5.0F, 5.0F);
  spreads(json);
  json.endObject();
  json.beginObject()
      .member("type", "beam")
      .member("list", "beams")
      .member("maxPerScene", static_cast<uint32_t>(kMaxBeamEffects));
  json.key("functions").beginArray();
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (partOf(capability) == ScenePart::Beam) json.value(capabilityName(capability));
  }
  json.endArray().key("shapes").beginArray();
  for (size_t i = 0; i <= static_cast<size_t>(DimmerShape::RampDown); ++i) {
    json.value(dimmerShapeName(static_cast<DimmerShape>(i)));
  }
  json.endArray().key("orders").beginArray();
  for (size_t i = 0; i < kGoboOrderCount; ++i) {
    json.value(goboOrderName(static_cast<GoboOrder>(i)));
  }
  json.endArray()
      .member("minGobos", static_cast<uint32_t>(kMinGoboSteps))
      .member("maxGobos", static_cast<uint32_t>(kMaxGoboSteps));
  range(json, "cyclesPerSecond", -5.0F, 5.0F);
  spreads(json);
  json.endObject().endArray();
  return finish(json);
}

// --- Fixtures ---

ApiResponse Api::handleFixtures(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Get) return listFixtures();
  if (request.method == HttpMethod::Post) return saveFixture(request, body, 0);
  return error(405, "method_not_allowed");
}

ApiResponse Api::handleFixture(const HttpRequest& request, std::string_view body, uint32_t id) {
  if (request.method == HttpMethod::Get) return showFixture(id);
  if (request.method == HttpMethod::Put) return saveFixture(request, body, id);
  if (request.method != HttpMethod::Delete) return error(405, "method_not_allowed");
  const EditResult result = controller_.deleteFixture(id);
  return result == EditResult::Ok ? done() : editError(result);
}

ApiResponse Api::saveFixture(const HttpRequest& request, std::string_view body, uint32_t id) {
  ApiResponse failed;
  if (!parseBody(request, body, failed)) return failed;
  const JsonValue root = document_.root();
  JsonProblem problem;
  if (id != 0 && findWholeFixture(controller_.show(), id) == Show::kNotFound) {
    return error(404, "not_found");
  }
  if (!readFixture(root, fixtureDraft_, problem)) return error(400, problem.code, problem.field);
  uint32_t revision = 0;
  const bool isNew = id == 0;
  if (!isNew && !root["revision"].get(revision)) return error(400, "invalid_value", "revision");
  const EditResult result = controller_.saveFixture(id, revision, fixtureDraft_);
  if (result != EditResult::Ok) return editError(result);
  return showFixture(id, isNew ? kCreated : kOk);
}

ApiResponse Api::showFixture(uint32_t id, uint16_t status) {
  const Show& show = controller_.show();
  const size_t index = findWholeFixture(show, id);
  if (index == Show::kNotFound) return error(404, "not_found");
  JsonWriter json = writer();
  writeFixture(json, show, index);
  return finish(json, status);
}

ApiResponse Api::listFixtures() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.patch.size(); ++i) {
    if (!show.patch.isFixture(i)) continue;
    const FixtureProfile& profile = show.patch.profile(i);
    json.beginObject()
        .member("id", show.fixtures[i].id)
        .member("name", show.fixtures[i].name.view())
        .member("address", uint32_t{show.patch.address(i).number()})
        .member("footprint", uint32_t{profile.footprint})
        .member("panRange", uint32_t{profile.motion.pan})
        .member("tiltRange", uint32_t{profile.motion.tilt})
        .key("channels")
        .beginArray();
    for (size_t k = 0; k < profile.footprint; ++k) writeChannelFunction(json, profile, k);
    json.endArray();
    if (profile.sectionCount > 1) writeSections(json, show, i);
    json.endObject();
  }
  json.endArray();
  return finish(json);
}

// The names and DMX values of all fixtures that have some, as pairs to save space.
ApiResponse Api::handleGobos(const HttpRequest& request) {
  if (request.method != HttpMethod::Get) return error(405, "method_not_allowed");
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.patch.size(); ++i) {
    if (!show.patch.isFixture(i) || show.patch.profile(i).goboCount == 0) continue;
    const FixtureProfile& profile = show.patch.profile(i);
    json.beginObject().member("fixture", show.fixtures[i].id).key("gobos").beginArray();
    for (size_t k = 0; k < profile.goboCount; ++k) {
      json.beginArray()
          .value(profile.gobos[k].name.view())
          .value(uint32_t{profile.gobos[k].value})
          .endArray();
    }
    json.endArray().endObject();
  }
  json.endArray();
  return finish(json);
}

// --- Groups ---

ApiResponse Api::handleGroups(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Get) return listGroups();
  if (request.method == HttpMethod::Post) return saveGroup(request, body, 0);
  return error(405, "method_not_allowed");
}

ApiResponse Api::handleGroup(const HttpRequest& request, std::string_view body, uint32_t id) {
  if (request.method == HttpMethod::Get) return showGroup(id);
  if (request.method == HttpMethod::Put) return saveGroup(request, body, id);
  if (request.method != HttpMethod::Delete) return error(405, "method_not_allowed");
  const EditResult result = controller_.deleteGroup(id);
  return result == EditResult::Ok ? done() : editError(result);
}

ApiResponse Api::saveGroup(const HttpRequest& request, std::string_view body, uint32_t id) {
  ApiResponse failed;
  if (!parseBody(request, body, failed)) return failed;
  const JsonValue root = document_.root();
  JsonProblem problem;
  if (id != 0 && controller_.show().findGroup(id) == Show::kNotFound) {
    return error(404, "not_found");
  }
  FixtureGroup group;
  if (!readGroup(root, controller_.show(), false, group, problem)) {
    return error(400, problem.code, problem.field);
  }
  uint32_t revision = 0;
  const bool isNew = id == 0;
  if (!isNew && !root["revision"].get(revision)) return error(400, "invalid_value", "revision");
  const EditResult result = controller_.saveGroup(id, revision, group);
  if (result != EditResult::Ok) return editError(result);
  return showGroup(id, isNew ? kCreated : kOk);
}

ApiResponse Api::showGroup(uint32_t id, uint16_t status) {
  const Show& show = controller_.show();
  const size_t index = show.findGroup(id);
  if (index == Show::kNotFound) return error(404, "not_found");
  JsonWriter json = writer();
  writeGroup(json, show, show.groupInfo[index], show.groups[index]);
  return finish(json, status);
}

// Groups are small, so the list is complete.
ApiResponse Api::listGroups() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.groupCount; ++i) {
    writeGroup(json, show, show.groupInfo[i], show.groups[i]);
  }
  json.endArray();
  return finish(json);
}

// --- Switches ---

ApiResponse Api::handleSwitches(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Get) return listSwitches();
  if (request.method == HttpMethod::Post) return saveSwitch(request, body, 0);
  return error(405, "method_not_allowed");
}

ApiResponse Api::handleSwitch(const HttpRequest& request, std::string_view body, uint32_t id) {
  if (request.method == HttpMethod::Get) return showSwitch(id);
  if (request.method == HttpMethod::Put) return saveSwitch(request, body, id);
  if (request.method != HttpMethod::Delete) return error(405, "method_not_allowed");
  const EditResult result = controller_.deleteSwitch(id);
  return result == EditResult::Ok ? done() : editError(result);
}

// Operates a switch. While a momentary one is held, "hold" must arrive more
// often than Controller::kHoldMs.
ApiResponse Api::handleSwitchState(const HttpRequest& request, std::string_view body,
                                   uint32_t id) {
  if (request.method != HttpMethod::Put) return error(405, "method_not_allowed");
  ApiResponse problem;
  if (!parseBody(request, body, problem)) return problem;
  const JsonValue root = document_.root();
  if (!hasOnlyMembers(root, {"state"})) return error(400, "unknown_field");
  char buffer[8];
  std::string_view state;
  SwitchAction action = SwitchAction::Off;
  if (!root["state"].getText(buffer, sizeof(buffer), state)) {
    return error(400, "invalid_value", "state");
  }
  if (state == "on") {
    action = SwitchAction::On;
  } else if (state == "hold") {
    action = SwitchAction::Hold;
  } else if (state != "off") {
    return error(400, "invalid_value", "state");
  }
  const EditResult result = controller_.operateSwitch(id, action);
  return result == EditResult::Ok ? showState() : editError(result);
}

ApiResponse Api::saveSwitch(const HttpRequest& request, std::string_view body, uint32_t id) {
  ApiResponse failed;
  if (!parseBody(request, body, failed)) return failed;
  const JsonValue root = document_.root();
  if (id != 0 && controller_.show().findSwitch(id) == Show::kNotFound) {
    return error(404, "not_found");
  }
  ShowSwitch entry;
  JsonProblem problem;
  if (!readSwitch(root, controller_.show(), false, entry, problem)) return error(400, problem.code, problem.field);
  uint32_t revision = 0;
  const bool isNew = id == 0;
  if (!isNew && !root["revision"].get(revision)) return error(400, "invalid_value", "revision");
  const EditResult result = controller_.saveSwitch(id, revision, entry);
  if (result != EditResult::Ok) return editError(result);
  return showSwitch(id, isNew ? kCreated : kOk);
}

ApiResponse Api::showSwitch(uint32_t id, uint16_t status) {
  const Show& show = controller_.show();
  const size_t index = show.findSwitch(id);
  if (index == Show::kNotFound) return error(404, "not_found");
  JsonWriter json = writer();
  writeSwitch(json, show.switches[index]);
  return finish(json, status);
}

ApiResponse Api::listSwitches() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.switchCount; ++i) writeSwitch(json, show.switches[i]);
  json.endArray();
  return finish(json);
}

// --- Live events ---

// Layers have one array for each fixture: the id, then the scenes for color,
// brightness and movement as in writeLayers().
void Api::writeState(JsonWriter& json) const {
  const LiveState live = controller_.live();
  json.beginObject()
      .member("version", version())
      .member("format", kStorageFormat)
      .member("updatable", isUpdatable_)
      .member("savesShow", controller_.savesShow())
      .member("storage", storageName(controller_.storageState()))
      .member("dmx", dmxName(live.dmx))
      .member("revision", live.revisions.any);
  json.key("revisions")
      .beginObject()
      .member("scenes", live.revisions.scenes)
      .member("fixtures", live.revisions.fixtures)
      .member("groups", live.revisions.groups)
      .member("switches", live.revisions.switches)
      .member("settings", live.revisions.settings)
      .endObject()
      .key("layers")
      .beginArray();
  const Show& show = controller_.show();
  for (size_t i = 0; i < show.patch.size(); ++i) {
    if (!show.patch.has(i)) continue;
    json.beginArray().value(show.fixtures[i].id);
    writeLayers(json, live.layers.fixtures[i]);
    json.endArray();
  }
  json.endArray();
  json.member("master", live.master)
      .member("speed", live.speed)
      .member("blackout", live.blackout)
      .member("automatic", live.automatic)
      .key("held");
  writeParts(json, live.held);
  json.key("switchesOn").beginArray();
  for (size_t i = 0; i < show.switchCount; ++i) {
    if (live.switchesOn.has(show.switches[i].id)) json.value(show.switches[i].id);
  }
  json.endArray();
  json.key("simulation")
      .beginObject()
      .member("bpm", live.bpm)
      .member("level", live.level)
      .member("silence", live.silence)
      .endObject()
      .key("audio")
      .beginObject()
      .member("state", audioName(live.audioState))
      .member("sourcesRevision", live.audioSourcesRevision)
      .key("source");
  writeAudioSource(json, live.audioSource);
  json.endObject().endObject();
}

// Sent many times per second, so fixtures are arrays without names: the id and
// then all capabilities but those of the beam in the order of the enum. Pan and
// tilt have 16 bits, everything else 8.
void Api::writeFrame(JsonWriter& json) {
  controller_.copyFrame(frame_);
  const Show& show = controller_.show();
  const AudioFeatures& audio = frame_.audio;
  json.beginObject()
      .member("frame", frame_.frame)
      .member("speed", percent(frame_.speed))
      .member("fading", frame_.fading)
      .key("audio")
      .beginObject()
      .member("level", percent(audio.level))
      .member("bass", percent(audio.bass))
      .member("mid", percent(audio.mid))
      .member("treble", percent(audio.treble))
      .member("beats", audio.beatCount)
      .member("bpm", percent(audio.bpm))
      .member("confidence", percent(audio.bpmConfidence))
      .member("soundChange", percent(audio.soundChange))
      .member("energy", percent(audio.energy))
      .member("silence", audio.silence)
      .key("energyLevel");
  if (frame_.energyLevel) {
    json.value(energyLevelName(*frame_.energyLevel));
  } else {
    json.null();
  }
  json.endObject()
      .key("fixtures")
      .beginArray();
  for (size_t i = 0; i < show.patch.size(); ++i) {
    if (!show.patch.has(i)) continue;
    json.beginArray().value(show.fixtures[i].id);
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      if (isBeam(capability)) continue;
      const uint32_t value = frame_.states[i].get(capability);
      const bool isPosition = capability == Capability::Pan || capability == Capability::Tilt;
      json.value(isPosition || isDiscrete(capability) ? value : value >> 8);
    }
    json.endArray();
  }
  json.endArray().endObject();
}

// All channels as one text with two hex digits each.
void Api::writeDmx(JsonWriter& json) {
  constexpr char kHex[] = "0123456789abcdef";
  controller_.copyFrame(frame_);
  std::array<char, kUniverseSize * 2> text{};
  for (size_t i = 0; i < kUniverseSize; ++i) {
    const uint8_t value = frame_.universe.get(i);
    text[i * 2] = kHex[value >> 4];
    text[i * 2 + 1] = kHex[value & 0x0F];
  }
  json.value(std::string_view(text.data(), text.size()));
}

}  // namespace uniglow

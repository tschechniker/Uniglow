// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/api.h"

#include "uniglow/version.h"

namespace uniglow {

namespace {

constexpr uint16_t kOk = 200;

// Reads an optional number. Returns false if it is present but not usable.
bool readOptional(const JsonValue& value, std::optional<float>& result) {
  if (!value.exists()) return true;
  double number = 0.0;
  if (!value.get(number)) return false;
  result = static_cast<float>(number);
  return true;
}

}  // namespace

std::string_view capabilityName(Capability capability) {
  constexpr std::array<std::string_view, kCapabilityCount> kNames = {
      "dimmer", "red", "green", "blue", "white", "amber",
      "uv",     "pan", "tilt",  "colorWheel", "gobo", "shutter"};
  return kNames[static_cast<size_t>(capability)];
}

ApiResponse Api::error(uint16_t status, std::string_view code, std::string_view field) {
  JsonWriter json = writer();
  json.beginObject().key("error").beginObject().member("code", code);
  if (!field.empty()) json.member("field", field);
  json.endObject().endObject();
  return {status, json.text()};
}

ApiResponse Api::finish(const JsonWriter& json, uint16_t status) {
  if (!json.ok()) return error(500, "response_too_large");
  return {status, json.text()};
}

// Fills document_ with a JSON object or returns an error.
ApiResponse Api::parseBody(const HttpRequest& request, std::string_view body) {
  // Browsers ask the server before another site may send this type.
  if (!isJsonContentType(request.contentType)) return error(415, "json_required");
  switch (document_.parse(body)) {
    case JsonError::None:
      break;
    case JsonError::TooLarge:
      return error(413, "too_large");
    case JsonError::TooDeep:
    case JsonError::TooComplex:
      return error(400, "too_complex");
    case JsonError::Syntax:
    case JsonError::DuplicateKey:
      return error(400, "invalid_json");
  }
  if (!document_.root().is(JsonType::Object)) return error(400, "invalid_json");
  return {kOk, {}};
}

ApiResponse Api::handle(const HttpRequest& request, std::string_view body) {
  if (request.path == "/api/state") return handleState(request, body);
  const bool isScenes = request.path == "/api/scenes";
  if (!isScenes && request.path != "/api/fixtures") return error(404, "not_found");
  if (request.method != HttpMethod::Get) return error(405, "method_not_allowed");
  return isScenes ? listScenes() : listFixtures();
}

ApiResponse Api::handleState(const HttpRequest& request, std::string_view body) {
  if (request.method == HttpMethod::Patch) {
    const ApiResponse parsed = parseBody(request, body);
    if (parsed.status != kOk) return parsed;

    const JsonValue root = document_.root();
    LiveChange change;
    for (JsonValue v = root.first(); v.exists(); v = v.next()) {
      const std::string_view key = v.key();
      if (key != "scene" && key != "master" && key != "speed" && key != "blackout") {
        return error(400, "unknown_field");
      }
    }
    const Show& show = controller_.show();
    if (const JsonValue value = root["scene"]; value.exists()) {
      uint32_t id = 0;
      if (!value.get(id)) return error(400, "invalid_value", "scene");
      for (size_t i = 0; i < show.sceneCount; ++i) {
        if (show.sceneInfo[i].id == id) change.scene = i;
      }
      if (!change.scene) return error(404, "not_found", "scene");
    }
    if (const JsonValue value = root["blackout"]; value.exists()) {
      bool flag = false;
      if (!value.get(flag)) return error(400, "invalid_value", "blackout");
      change.blackout = flag;
    }
    if (!readOptional(root["master"], change.master)) {
      return error(400, "invalid_value", "master");
    }
    if (!readOptional(root["speed"], change.speed)) return error(400, "invalid_value", "speed");
    if (!controller_.change(change)) return error(400, "invalid_value");
  } else if (request.method != HttpMethod::Get) {
    return error(405, "method_not_allowed");
  }
  JsonWriter json = writer();
  writeState(json);
  return finish(json);
}

ApiResponse Api::listScenes() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.sceneCount; ++i) {
    json.beginObject()
        .member("id", show.sceneInfo[i].id)
        .member("name", show.scenes[i].name.view())
        .endObject();
  }
  json.endArray();
  return finish(json);
}

ApiResponse Api::listFixtures() {
  const Show& show = controller_.show();
  JsonWriter json = writer();
  json.beginArray();
  for (size_t i = 0; i < show.patch.size(); ++i) {
    const FixtureProfile& profile = show.patch.profile(i);
    json.beginObject()
        .member("id", show.fixtures[i].id)
        .member("name", show.fixtures[i].name.view())
        .member("address", uint32_t{show.patch.address(i).number()})
        .member("footprint", uint32_t{profile.footprint})
        .key("capabilities")
        .beginArray();
    for (size_t k = 0; k < profile.mappingCount; ++k) {
      json.value(capabilityName(profile.mappings[k].capability));
    }
    json.endArray().endObject();
  }
  json.endArray();
  return finish(json);
}

void Api::writeState(JsonWriter& json) const {
  const LiveState live = controller_.live();
  json.beginObject().member("version", version()).member("revision", live.revision).key("scene");
  if (live.scene < controller_.show().sceneCount) {
    json.value(controller_.show().sceneInfo[live.scene].id);
  } else {
    json.null();
  }
  json.member("master", live.master)
      .member("speed", live.speed)
      .member("blackout", live.blackout)
      .endObject();
}

// Sent many times per second, so fixtures are arrays without names: the id and
// then all capabilities in the order of the enum. Pan and tilt have 16 bits,
// everything else 8.
void Api::writeFrame(JsonWriter& json) {
  controller_.copyFrame(frame_);
  json.beginObject()
      .member("frame", frame_.frame)
      .member("speed", frame_.speed)
      .member("fading", frame_.fading)
      .key("fixtures")
      .beginArray();
  for (size_t i = 0; i < frame_.fixtureCount; ++i) {
    json.beginArray().value(controller_.show().fixtures[i].id);
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      const uint32_t value = frame_.states[i].get(capability);
      const bool isPosition = capability == Capability::Pan || capability == Capability::Tilt;
      json.value(isPosition || isDiscrete(capability) ? value : value >> 8);
    }
    json.endArray();
  }
  json.endArray().endObject();
}

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/show_json.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

constexpr float kMaxCyclesPerSecond = 5.0F;
constexpr uint32_t kMaxFadeMs = 60000;
constexpr uint32_t kMaxBeats = 64;  // per color and per fade
constexpr uint32_t kMaxBeatsPerCycle = 256;
constexpr double kCycle = 4294967296.0;  // 2^32
constexpr size_t kNameBuffer = Name::kMaxBytes;

// Five decimals are finer than 16 bits, so values survive a round trip.
float rounded(double value) { return static_cast<float>(std::round(value * 1e5) / 1e5); }

float toFraction(uint16_t value) { return rounded(static_cast<double>(value) / kFullValue); }

bool fail(JsonProblem& problem, std::string_view field, std::string_view code = "invalid_value") {
  problem = {code, field};
  return false;
}

bool readNumber(const JsonValue& value, double low, double high, double& result) {
  double number = 0.0;
  if (!value.get(number) || number < low || number > high) return false;
  result = number;
  return true;
}

bool readFloat(const JsonValue& value, float low, float high, float& result) {
  double number = 0.0;
  if (!readNumber(value, static_cast<double>(low), static_cast<double>(high), number)) return false;
  result = static_cast<float>(number);
  return true;
}

bool readWhole(const JsonValue& value, uint32_t low, uint32_t high, uint32_t& result) {
  uint32_t number = 0;
  if (!value.get(number) || number < low || number > high) return false;
  result = number;
  return true;
}

// Beats are missing in scenes from older versions. That means 0.
template <typename T>
bool readBeats(const JsonValue& value, uint32_t high, T& result) {
  uint32_t number = 0;
  if (value.exists() && !readWhole(value, 0, high, number)) return false;
  result = static_cast<T>(number);
  return true;
}

bool readFraction(const JsonValue& value, uint16_t& result) {
  double number = 0.0;
  if (!readNumber(value, 0.0, 1.0, number)) return false;
  result = static_cast<uint16_t>(std::lround(number * kFullValue));
  return true;
}

// A shift within a cycle. A whole cycle is the same as none.
bool readOffset(const JsonValue& value, uint32_t& result) {
  double number = 0.0;
  if (!readNumber(value, 0.0, 1.0, number)) return false;
  result = static_cast<uint32_t>(static_cast<uint64_t>(number * kCycle));
  return true;
}

bool readName(const JsonValue& value, Name& name) {
  char buffer[kNameBuffer];
  std::string_view text;
  return value.getText(buffer, sizeof(buffer), text) && name.set(text);
}

bool findCapability(std::string_view name, Capability& result) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    result = static_cast<Capability>(i);
    if (capabilityName(result) == name) return true;
  }
  return false;
}

void writeColor(JsonWriter& json, const Rgb& color) {
  constexpr char kHex[] = "0123456789abcdef";
  char text[7] = {'#'};
  size_t i = 1;
  for (const uint16_t part : {color.red, color.green, color.blue}) {
    text[i++] = kHex[part >> 12];
    text[i++] = kHex[part >> 8 & 0x0F];
  }
  json.value(std::string_view(text, sizeof(text)));
}

bool readColor(const JsonValue& value, Rgb& color) {
  char buffer[7];
  std::string_view text;
  if (!value.getText(buffer, sizeof(buffer), text) || text.size() != 7 || text[0] != '#') {
    return false;
  }
  uint32_t rgb = 0;
  for (const char c : text.substr(1)) {
    uint32_t digit = 0;
    if (c >= '0' && c <= '9') {
      digit = static_cast<uint32_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = static_cast<uint32_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      digit = static_cast<uint32_t>(c - 'A' + 10);
    } else {
      return false;
    }
    rgb = rgb << 4 | digit;
  }
  const auto part = [rgb](unsigned shift) {
    return static_cast<uint16_t>((rgb >> shift & 0xFFU) * 257U);
  };
  color = {part(16), part(8), part(0)};
  return true;
}

void writePair(JsonWriter& json, uint16_t pan, uint16_t tilt) {
  json.beginArray().value(toFraction(pan)).value(toFraction(tilt)).endArray();
}

bool readPair(const JsonValue& value, uint16_t& pan, uint16_t& tilt) {
  if (!value.is(JsonType::Array) || value.size() != 2) return false;
  return readFraction(value.first(), pan) && readFraction(value.first().next(), tilt);
}

bool readGradient(const JsonValue& value, ColorGradient& gradient) {
  if (!hasOnlyMembers(value, {"colors", "cyclesPerSecond", "beatsPerColor"})) return false;
  const JsonValue colors = value["colors"];
  if (!colors.is(JsonType::Array)) return false;
  gradient = ColorGradient();
  for (JsonValue color = colors.first(); color.exists(); color = color.next()) {
    if (gradient.colorCount >= kMaxGradientColors) return false;
    if (!readColor(color, gradient.colors[gradient.colorCount])) return false;
    ++gradient.colorCount;
  }
  return gradient.colorCount > 0 && readFloat(value["cyclesPerSecond"], -kMaxCyclesPerSecond,
                                              kMaxCyclesPerSecond, gradient.cyclesPerSecond) &&
         readBeats(value["beatsPerColor"], kMaxBeats, gradient.beatsPerColor);
}

// Only circles have no shape: they come from versions without other shapes.
bool readShape(const JsonValue& value, MovementShape& shape) {
  shape = MovementShape::Circle;
  if (!value.exists()) return true;
  char buffer[16];
  std::string_view text;
  if (!value.getText(buffer, sizeof(buffer), text)) return false;
  for (size_t i = 0; i < kMovementShapeCount; ++i) {
    shape = static_cast<MovementShape>(i);
    if (movementShapeName(shape) == text) return true;
  }
  return false;
}

bool readPoints(const JsonValue& value, Movement& movement) {
  if (!value.exists()) return true;
  if (!value.is(JsonType::Array)) return false;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    if (movement.pointCount >= movement.points.size()) return false;
    PanTilt& point = movement.points[movement.pointCount];
    if (!readPair(v, point.pan, point.tilt)) return false;
    ++movement.pointCount;
  }
  return true;
}

bool readMovement(const JsonValue& value, Movement& movement) {
  if (!hasOnlyMembers(value, {"shape", "center", "radius", "rotation", "seed", "hold", "points",
                              "cyclesPerSecond", "beatsPerCycle"})) {
    return false;
  }
  movement = Movement();
  uint32_t seed = 0;
  if (!readShape(value["shape"], movement.shape) || !readPoints(value["points"], movement) ||
      (value["rotation"].exists() && !readOffset(value["rotation"], movement.rotation)) ||
      (value["hold"].exists() && !readFraction(value["hold"], movement.hold)) ||
      (value["seed"].exists() && !readWhole(value["seed"], 0, 65535, seed))) {
    return false;
  }
  movement.seed = static_cast<uint16_t>(seed);
  return movement.isValid() &&
         readPair(value["center"], movement.center.pan, movement.center.tilt) &&
         readPair(value["radius"], movement.panRadius, movement.tiltRadius) &&
         readFloat(value["cyclesPerSecond"], -kMaxCyclesPerSecond, kMaxCyclesPerSecond,
                   movement.cyclesPerSecond) &&
         readBeats(value["beatsPerCycle"], kMaxBeatsPerCycle, movement.beatsPerCycle);
}

// Finds the value whose name is the text.
template <typename T>
bool readNamed(const JsonValue& value, size_t count, std::string_view (*nameOf)(T), T& result) {
  char buffer[16];
  std::string_view text;
  if (!value.getText(buffer, sizeof(buffer), text)) return false;
  for (size_t i = 0; i < count; ++i) {
    result = static_cast<T>(i);
    if (nameOf(result) == text) return true;
  }
  return false;
}

bool readDimmer(const JsonValue& value, DimmerEffect& dimmer) {
  if (!hasOnlyMembers(value, {"shape", "low", "high", "hold", "fade", "pattern", "width",
                              "cyclesPerSecond", "beatsPerCycle"})) {
    return false;
  }
  dimmer = DimmerEffect();
  uint32_t width = 0;
  if (!readNamed(value["shape"], kDimmerShapeCount, dimmerShapeName, dimmer.shape) ||
      !readNamed(value["pattern"], kChasePatternCount, chasePatternName, dimmer.pattern) ||
      !readFraction(value["low"], dimmer.low) || !readFraction(value["high"], dimmer.high) ||
      !readFraction(value["hold"], dimmer.hold) || !readFraction(value["fade"], dimmer.fade) ||
      !readWhole(value["width"], 1, kMaxFixtures, width)) {
    return false;
  }
  dimmer.width = static_cast<uint8_t>(width);
  return readFloat(value["cyclesPerSecond"], -kMaxCyclesPerSecond, kMaxCyclesPerSecond,
                   dimmer.cyclesPerSecond) &&
         readBeats(value["beatsPerCycle"], kMaxBeatsPerCycle, dimmer.beatsPerCycle) &&
         dimmer.isValid();
}

bool readBase(const JsonValue& value, FixtureState& state) {
  if (!value.is(JsonType::Object)) return false;
  state = FixtureState();
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    Capability capability = Capability::Dimmer;
    if (!findCapability(v.key(), capability)) return false;
    uint16_t number = 0;
    if (isDiscrete(capability)) {
      uint32_t whole = 0;
      if (!readWhole(v, 0, capability == Capability::Shutter ? 1 : 255, whole)) return false;
      number = static_cast<uint16_t>(whole);
    } else if (!readFraction(v, number)) {
      return false;
    }
    state.set(capability, number);
  }
  return true;
}

// Reads the index of an effect or null.
bool readEffect(const JsonValue& value, uint8_t count, int8_t& result) {
  if (value.is(JsonType::Null)) {
    result = FixtureAssignment::kNone;
    return true;
  }
  uint32_t index = 0;
  if (count == 0 || !readWhole(value, 0, count - 1U, index)) return false;
  result = static_cast<int8_t>(index);
  return true;
}

// Both members are missing in scenes from older versions.
bool readDimmerChoice(const JsonValue& value, uint8_t count, FixtureAssignment& assignment) {
  assignment.dimmer = FixtureAssignment::kNone;
  assignment.dimmerOffset = 0;
  const JsonValue dimmer = value["dimmer"];
  const JsonValue offset = value["dimmerOffset"];
  return (!dimmer.exists() || readEffect(dimmer, count, assignment.dimmer)) &&
         (!offset.exists() || readOffset(offset, assignment.dimmerOffset));
}

bool readAssignment(const JsonValue& value, const Scene& scene, FixtureAssignment& assignment) {
  return hasOnlyMembers(value, {"id", "base", "gradient", "gradientOffset", "movement",
                                "movementOffset", "dimmer", "dimmerOffset"}) &&
         readBase(value["base"], assignment.base) &&
         readEffect(value["gradient"], scene.gradientCount, assignment.gradient) &&
         readOffset(value["gradientOffset"], assignment.gradientOffset) &&
         readEffect(value["movement"], scene.movementCount, assignment.movement) &&
         readOffset(value["movementOffset"], assignment.movementOffset) &&
         readDimmerChoice(value, scene.dimmerCount, assignment);
}

void writeEffect(JsonWriter& json, std::string_view name, std::string_view offsetName, int8_t index,
                 uint32_t offset) {
  json.key(name);
  if (index == FixtureAssignment::kNone) {
    json.null();
  } else {
    json.value(static_cast<uint32_t>(index));
  }
  json.member(offsetName, rounded(static_cast<double>(offset) / kCycle));
}

}  // namespace

std::string_view movementShapeName(MovementShape shape) {
  switch (shape) {
    case MovementShape::Circle:
      return "circle";
    case MovementShape::Line:
      return "line";
    case MovementShape::Eight:
      return "eight";
    case MovementShape::Rectangle:
      return "rectangle";
    case MovementShape::Star:
      return "star";
    case MovementShape::Random:
      return "random";
    case MovementShape::Points:
      return "points";
  }
  return {};
}

std::string_view dimmerShapeName(DimmerShape shape) {
  switch (shape) {
    case DimmerShape::Sine:
      return "sine";
    case DimmerShape::Triangle:
      return "triangle";
    case DimmerShape::RampUp:
      return "rampUp";
    case DimmerShape::RampDown:
      return "rampDown";
    case DimmerShape::Pulse:
      return "pulse";
    case DimmerShape::Chase:
      return "chase";
  }
  return {};
}

std::string_view chasePatternName(ChasePattern pattern) {
  switch (pattern) {
    case ChasePattern::Forward:
      return "forward";
    case ChasePattern::Bounce:
      return "bounce";
    case ChasePattern::Center:
      return "center";
    case ChasePattern::Alternate:
      return "alternate";
    case ChasePattern::Fill:
      return "fill";
  }
  return {};
}

bool hasOnlyMembers(const JsonValue& object, std::initializer_list<std::string_view> names) {
  if (!object.is(JsonType::Object)) return false;
  for (JsonValue v = object.first(); v.exists(); v = v.next()) {
    if (std::find(names.begin(), names.end(), v.key()) == names.end()) return false;
  }
  return true;
}

std::string_view capabilityName(Capability capability) {
  constexpr std::array<std::string_view, kCapabilityCount> kNames = {
      "dimmer", "red", "green", "blue", "white", "amber",
      "uv",     "pan", "tilt",  "colorWheel", "gobo", "shutter"};
  return kNames[static_cast<size_t>(capability)];
}

// --- Fixtures ---

void writeFixture(JsonWriter& json, const Show& show, size_t fixture) {
  writeFixture(json, show.fixtures[fixture], show.patch.profile(fixture),
               show.patch.address(fixture));
}

void writeFixture(JsonWriter& json, const FixtureInfo& info, const FixtureProfile& profile,
                  DmxAddress address) {
  json.beginObject()
      .member("id", info.id)
      .member("revision", info.revision)
      .member("name", info.name.view())
      .member("address", uint32_t{address.number()})
      .member("footprint", uint32_t{profile.footprint})
      .member("shutterOpen", uint32_t{profile.shutterOpen})
      .member("shutterClosed", uint32_t{profile.shutterClosed})
      .key("channels")
      .beginArray();
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    // Like in manuals, the channels of a fixture count from 1.
    const ChannelMapping& mapping = profile.mappings[i];
    json.beginObject()
        .member("type", capabilityName(mapping.capability))
        .member("channel", static_cast<uint32_t>(mapping.offset + 1));
    if (mapping.fineOffset != ChannelMapping::kNoFine) {
      json.member("fine", static_cast<uint32_t>(mapping.fineOffset) + 1U);
    }
    json.endObject();
  }
  json.endArray().endObject();
}

bool readFixture(const JsonValue& value, FixtureDraft& draft, JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "address", "footprint", "shutterOpen",
                              "shutterClosed", "channels"})) {
    return fail(problem, {}, "unknown_field");
  }
  if (!readName(value["name"], draft.name)) return fail(problem, "name");

  uint32_t number = 0;
  if (!value["address"].get(number)) return fail(problem, "address");
  const std::optional<DmxAddress> address = DmxAddress::fromNumber(number);
  if (!address) return fail(problem, "address", "out_of_range");
  draft.address = *address;

  FixtureProfile& profile = draft.profile;
  profile = FixtureProfile();
  if (!readWhole(value["footprint"], 1, kUniverseSize, number)) return fail(problem, "footprint");
  profile.footprint = static_cast<uint16_t>(number);
  if (!readWhole(value["shutterOpen"], 0, 255, number)) return fail(problem, "shutterOpen");
  profile.shutterOpen = static_cast<uint8_t>(number);
  if (!readWhole(value["shutterClosed"], 0, 255, number)) return fail(problem, "shutterClosed");
  profile.shutterClosed = static_cast<uint8_t>(number);

  const JsonValue channels = value["channels"];
  if (!channels.is(JsonType::Array)) return fail(problem, "channels");
  for (JsonValue v = channels.first(); v.exists(); v = v.next()) {
    if (profile.mappingCount >= profile.mappings.size()) return fail(problem, "channels");
    if (!hasOnlyMembers(v, {"type", "channel", "fine"})) return fail(problem, "channels");
    ChannelMapping& mapping = profile.mappings[profile.mappingCount++];
    char buffer[16];
    std::string_view type;
    if (!v["type"].getText(buffer, sizeof(buffer), type) ||
        !findCapability(type, mapping.capability) ||
        !readWhole(v["channel"], 1, kUniverseSize, number)) {
      return fail(problem, "channels");
    }
    mapping.offset = static_cast<uint16_t>(number - 1);
    if (v["fine"].exists()) {
      if (!readWhole(v["fine"], 1, kUniverseSize, number)) return fail(problem, "channels");
      mapping.fineOffset = static_cast<int16_t>(number - 1);
    }
  }
  return profile.isValid() || fail(problem, "channels");
}

// --- Scenes ---

void writeScene(JsonWriter& json, const Show& show, const SceneInfo& info, const Scene& scene) {
  json.beginObject()
      .member("id", info.id)
      .member("revision", info.revision)
      .member("name", scene.name.view())
      .member("fadeMs", scene.fadeMs)
      .member("fadeBeats", uint32_t{scene.fadeBeats})
      .member("followsTempo", scene.followsTempo)
      .member("changesOnBeats", scene.changesOnBeats);

  json.key("gradients").beginArray();
  for (size_t i = 0; i < scene.gradientCount; ++i) {
    const ColorGradient& gradient = scene.gradients[i];
    json.beginObject().key("colors").beginArray();
    for (size_t k = 0; k < gradient.colorCount; ++k) writeColor(json, gradient.colors[k]);
    json.endArray()
        .member("cyclesPerSecond", gradient.cyclesPerSecond)
        .member("beatsPerColor", uint32_t{gradient.beatsPerColor})
        .endObject();
  }
  json.endArray().key("movements").beginArray();
  for (size_t i = 0; i < scene.movementCount; ++i) {
    const Movement& movement = scene.movements[i];
    json.beginObject().member("shape", movementShapeName(movement.shape));
    writePair(json.key("center"), movement.center.pan, movement.center.tilt);
    writePair(json.key("radius"), movement.panRadius, movement.tiltRadius);
    json.member("rotation", rounded(static_cast<double>(movement.rotation) / kCycle))
        .member("seed", uint32_t{movement.seed})
        .member("hold", toFraction(movement.hold))
        .key("points")
        .beginArray();
    for (size_t k = 0; k < movement.pointCount; ++k) {
      writePair(json, movement.points[k].pan, movement.points[k].tilt);
    }
    json.endArray()
        .member("cyclesPerSecond", movement.cyclesPerSecond)
        .member("beatsPerCycle", uint32_t{movement.beatsPerCycle})
        .endObject();
  }

  json.endArray().key("dimmers").beginArray();
  for (size_t i = 0; i < scene.dimmerCount; ++i) {
    const DimmerEffect& dimmer = scene.dimmers[i];
    json.beginObject()
        .member("shape", dimmerShapeName(dimmer.shape))
        .member("low", toFraction(dimmer.low))
        .member("high", toFraction(dimmer.high))
        .member("hold", toFraction(dimmer.hold))
        .member("fade", toFraction(dimmer.fade))
        .member("pattern", chasePatternName(dimmer.pattern))
        .member("width", uint32_t{dimmer.width})
        .member("cyclesPerSecond", dimmer.cyclesPerSecond)
        .member("beatsPerCycle", uint32_t{dimmer.beatsPerCycle})
        .endObject();
  }

  json.endArray().key("fixtures").beginArray();
  const FixtureState defaults;
  for (size_t i = 0; i < scene.assignmentCount; ++i) {
    const FixtureAssignment& assignment = scene.assignments[i];
    json.beginObject().member("id", show.fixtures[assignment.fixture].id);
    json.key("base").beginObject();
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      const uint16_t value = assignment.base.get(capability);
      if (value == defaults.get(capability)) continue;
      if (isDiscrete(capability)) {
        json.member(capabilityName(capability), uint32_t{value});
      } else {
        json.member(capabilityName(capability), toFraction(value));
      }
    }
    json.endObject();
    writeEffect(json, "gradient", "gradientOffset", assignment.gradient, assignment.gradientOffset);
    writeEffect(json, "movement", "movementOffset", assignment.movement, assignment.movementOffset);
    writeEffect(json, "dimmer", "dimmerOffset", assignment.dimmer, assignment.dimmerOffset);
    json.endObject();
  }
  json.endArray().endObject();
}

bool readScene(const JsonValue& value, const Show& show, bool skipUnknownFixtures, Scene& scene,
               JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "fadeMs", "fadeBeats", "followsTempo",
                              "changesOnBeats", "gradients", "movements", "dimmers",
                              "fixtures"})) {
    return fail(problem, {}, "unknown_field");
  }
  scene.assignmentCount = scene.gradientCount = scene.movementCount = scene.dimmerCount = 0;
  if (!readName(value["name"], scene.name)) return fail(problem, "name");
  if (!readWhole(value["fadeMs"], 0, kMaxFadeMs, scene.fadeMs)) return fail(problem, "fadeMs");
  if (!readBeats(value["fadeBeats"], kMaxBeats, scene.fadeBeats)) return fail(problem, "fadeBeats");
  if (!value["followsTempo"].get(scene.followsTempo)) return fail(problem, "followsTempo");
  if (!value["changesOnBeats"].get(scene.changesOnBeats)) return fail(problem, "changesOnBeats");

  const JsonValue gradients = value["gradients"];
  if (!gradients.is(JsonType::Array)) return fail(problem, "gradients");
  for (JsonValue v = gradients.first(); v.exists(); v = v.next()) {
    if (scene.gradientCount >= scene.gradients.size() ||
        !readGradient(v, scene.gradients[scene.gradientCount])) {
      return fail(problem, "gradients");
    }
    ++scene.gradientCount;
  }
  const JsonValue movements = value["movements"];
  if (!movements.is(JsonType::Array)) return fail(problem, "movements");
  for (JsonValue v = movements.first(); v.exists(); v = v.next()) {
    if (scene.movementCount >= scene.movements.size() ||
        !readMovement(v, scene.movements[scene.movementCount])) {
      return fail(problem, "movements");
    }
    ++scene.movementCount;
  }
  const JsonValue dimmers = value["dimmers"];  // missing in scenes from older versions
  if (dimmers.exists() && !dimmers.is(JsonType::Array)) return fail(problem, "dimmers");
  for (JsonValue v = dimmers.first(); v.exists(); v = v.next()) {
    if (scene.dimmerCount >= scene.dimmers.size() ||
        !readDimmer(v, scene.dimmers[scene.dimmerCount])) {
      return fail(problem, "dimmers");
    }
    ++scene.dimmerCount;
  }

  const JsonValue fixtures = value["fixtures"];
  if (!fixtures.is(JsonType::Array)) return fail(problem, "fixtures");
  for (JsonValue v = fixtures.first(); v.exists(); v = v.next()) {
    if (scene.assignmentCount >= scene.assignments.size()) return fail(problem, "fixtures");
    FixtureAssignment& assignment = scene.assignments[scene.assignmentCount];
    uint32_t id = 0;
    if (!readAssignment(v, scene, assignment) || !v["id"].get(id)) return fail(problem, "fixtures");
    const size_t fixture = show.findFixture(id);
    if (fixture == Show::kNotFound) {
      if (skipUnknownFixtures) continue;
      return fail(problem, "fixtures", "unknown_fixture");
    }
    assignment.fixture = static_cast<uint8_t>(fixture);
    ++scene.assignmentCount;
  }
  return scene.isValid(show.patch.size()) || fail(problem, "fixtures");
}

// --- Groups ---

void writeGroup(JsonWriter& json, const Show& show, const GroupInfo& info,
                const FixtureGroup& group) {
  json.beginObject()
      .member("id", info.id)
      .member("revision", info.revision)
      .member("name", group.name.view())
      .key("fixtures")
      .beginArray();
  for (size_t i = 0; i < group.fixtureCount; ++i) json.value(show.fixtures[group.fixtures[i]].id);
  json.endArray().endObject();
}

bool readGroup(const JsonValue& value, const Show& show, bool skipUnknownFixtures,
               FixtureGroup& group, JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "fixtures"})) {
    return fail(problem, {}, "unknown_field");
  }
  group.fixtureCount = 0;
  if (!readName(value["name"], group.name)) return fail(problem, "name");
  const JsonValue fixtures = value["fixtures"];
  if (!fixtures.is(JsonType::Array)) return fail(problem, "fixtures");
  for (JsonValue v = fixtures.first(); v.exists(); v = v.next()) {
    uint32_t id = 0;
    if (!v.get(id)) return fail(problem, "fixtures");
    const size_t fixture = show.findFixture(id);
    if (fixture == Show::kNotFound) {
      if (skipUnknownFixtures) continue;
      return fail(problem, "fixtures", "unknown_fixture");
    }
    if (!group.add(fixture)) return fail(problem, "fixtures");
  }
  return true;
}

// --- Settings ---

void writeSettings(JsonWriter& json, const EngineConfig& config, uint32_t revision) {
  json.beginObject().member("revision", revision).member("maxFlashHz", config.maxFlashHz);
  json.key("tempoSpeed")
      .beginObject()
      .member("enabled", config.tempoSpeed.enabled)
      .member("referenceBpm", config.tempoSpeed.referenceBpm)
      .member("minFactor", config.tempoSpeed.minFactor)
      .member("maxFactor", config.tempoSpeed.maxFactor)
      .member("minConfidence", config.tempoSpeed.minConfidence)
      .member("smoothingMs", config.tempoSpeed.smoothingMs)
      .endObject();
  json.key("beatScene")
      .beginObject()
      .member("enabled", config.beatScene.enabled)
      .member("beats", config.beatScene.beats)
      .member("minDurationMs", config.beatScene.minDurationMs)
      .endObject()
      .endObject();
}

bool readSettings(const JsonValue& value, EngineConfig& config, JsonProblem& problem) {
  const JsonValue tempo = value["tempoSpeed"];
  const JsonValue beats = value["beatScene"];
  if (!hasOnlyMembers(value, {"revision", "maxFlashHz", "tempoSpeed", "beatScene"})) {
    return fail(problem, {}, "unknown_field");
  }
  if (!hasOnlyMembers(tempo, {"enabled", "referenceBpm", "minFactor", "maxFactor", "minConfidence",
                              "smoothingMs"})) {
    return fail(problem, "tempoSpeed");
  }
  if (!hasOnlyMembers(beats, {"enabled", "beats", "minDurationMs"})) {
    return fail(problem, "beatScene");
  }
  if (!readFloat(value["maxFlashHz"], 0.5F, 3.0F, config.maxFlashHz)) {
    return fail(problem, "maxFlashHz");
  }
  TempoSpeedConfig& speed = config.tempoSpeed;
  if (!tempo["enabled"].get(speed.enabled)) return fail(problem, "tempoSpeed");
  if (!readFloat(tempo["referenceBpm"], 40.0F, 240.0F, speed.referenceBpm)) {
    return fail(problem, "referenceBpm");
  }
  if (!readFloat(tempo["minFactor"], 0.1F, 1.0F, speed.minFactor)) {
    return fail(problem, "minFactor");
  }
  if (!readFloat(tempo["maxFactor"], 1.0F, 4.0F, speed.maxFactor)) {
    return fail(problem, "maxFactor");
  }
  if (!readFloat(tempo["minConfidence"], 0.0F, 1.0F, speed.minConfidence)) {
    return fail(problem, "minConfidence");
  }
  if (!readWhole(tempo["smoothingMs"], 200, 10000, speed.smoothingMs)) {
    return fail(problem, "smoothingMs");
  }
  BeatSceneConfig& scenes = config.beatScene;
  if (!beats["enabled"].get(scenes.enabled)) return fail(problem, "beatScene");
  if (!readWhole(beats["beats"], 1, 256, scenes.beats)) return fail(problem, "beats");
  if (!readWhole(beats["minDurationMs"], kMinSceneDurationMs, 600000, scenes.minDurationMs)) {
    return fail(problem, "minDurationMs");
  }
  return true;
}

}  // namespace uniglow

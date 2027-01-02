// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/show_json.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace uniglow {

namespace {

constexpr float kMaxCyclesPerSecond = 5.0F;
constexpr uint32_t kMaxFadeMs = 60000;
constexpr uint32_t kMaxBeats = 64;  // per color and per fade
constexpr uint32_t kMaxBeatsPerCycle = 256;
constexpr double kCycle = 4294967296.0;  // 2^32
constexpr size_t kNameBuffer = Name::kMaxBytes;
constexpr std::string_view kFixed = "fixed";  // instead of a capability
// They take red, green and blue away.
constexpr std::array<std::string_view, 3> kFilterNames = {"cyan", "magenta", "yellow"};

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

template <typename T>
bool readBeats(const JsonValue& value, uint32_t high, T& result) {
  uint32_t number = 0;
  if (!readWhole(value, 0, high, number)) return false;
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

bool readGoboName(const JsonValue& value, Name& name) {
  return readName(value, name) && name.view().size() <= kMaxGoboNameBytes;
}

bool findCapability(std::string_view name, Capability& result) {
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    result = static_cast<Capability>(i);
    if (capabilityName(result) == name) return true;
  }
  return false;
}

bool findFunction(std::string_view name, ChannelMapping& result) {
  for (size_t i = 0; i < kFilterNames.size(); ++i) {
    if (kFilterNames[i] != name) continue;
    result.capability = static_cast<Capability>(static_cast<size_t>(Capability::Red) + i);
    result.isFilter = true;
    return true;
  }
  return findCapability(name, result.capability);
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

// Hundredths of a degree are finer than any head.
float roundedDegrees(float value) { return std::round(value * 100.0F) / 100.0F; }

void writeDegrees(JsonWriter& json, float first, float second) {
  json.beginArray().value(roundedDegrees(first)).value(roundedDegrees(second)).endArray();
}

bool isPair(const JsonValue& value) { return value.is(JsonType::Array) && value.size() == 2; }

bool readCenter(const JsonValue& value, Direction& center) {
  return isPair(value) &&
         readFloat(value.first(), -Movement::kMaxPan, Movement::kMaxPan, center.pan) &&
         readFloat(value.first().next(), 0.0F, Movement::kMaxTilt, center.tilt);
}

bool readSize(const JsonValue& value, Movement& movement) {
  return isPair(value) && readFloat(value.first(), 0.0F, Movement::kMaxSize, movement.width) &&
         readFloat(value.first().next(), 0.0F, Movement::kMaxSize, movement.height);
}

// Up to version 9, center and radius were shares of the movement range. Nobody
// knows how many degrees that were, so these movements get the usual ones.
bool readPlace(const JsonValue& value, Movement& movement) {
  if (value["radius"].exists()) {
    PanTilt ignored;
    return !value["size"].exists() && readPair(value["center"], ignored.pan, ignored.tilt) &&
           readPair(value["radius"], ignored.pan, ignored.tilt);
  }
  return readCenter(value["center"], movement.center) && readSize(value["size"], movement);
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

template <typename Effect>
bool readCommon(const JsonValue& value, Effect& effect) {
  const JsonValue wholeFixtures = value["wholeFixtures"];  // missing in older shows
  return (!wholeFixtures.exists() || wholeFixtures.get(effect.wholeFixtures)) &&
         value["followsTempo"].get(effect.followsTempo) &&
         readNamed(value["spread"], kSpreadCount, spreadName, effect.spread);
}

template <typename Effect>
void writeCommon(JsonWriter& json, const Effect& effect) {
  json.member("followsTempo", effect.followsTempo).member("spread", spreadName(effect.spread));
  if (effect.wholeFixtures) json.member("wholeFixtures", true);
}

bool readGradient(const JsonValue& value, ColorGradient& gradient) {
  if (!hasOnlyMembers(value, {"colors", "cyclesPerSecond", "beatsPerColor", "followsTempo",
                              "spread", "wholeFixtures"})) {
    return false;
  }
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
         readBeats(value["beatsPerColor"], kMaxBeats, gradient.beatsPerColor) &&
         readCommon(value, gradient);
}

bool readPoints(const JsonValue& value, Movement& movement) {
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
  if (!hasOnlyMembers(value, {"shape", "center", "radius", "size", "rotation", "seed", "hold",
                              "points", "cyclesPerSecond", "beatsPerCycle", "followsTempo", "spread",
                              "wholeFixtures"})) {
    return false;
  }
  movement = Movement();
  uint32_t seed = 0;
  if (!readNamed(value["shape"], kMovementShapeCount, movementShapeName, movement.shape) ||
      !readPoints(value["points"], movement) ||
      !readOffset(value["rotation"], movement.rotation) ||
      !readFraction(value["hold"], movement.hold) ||
      !readWhole(value["seed"], 0, 65535, seed)) {
    return false;
  }
  movement.seed = static_cast<uint16_t>(seed);
  return movement.isValid() &&
         readPlace(value, movement) &&
         readFloat(value["cyclesPerSecond"], -kMaxCyclesPerSecond, kMaxCyclesPerSecond,
                   movement.cyclesPerSecond) &&
         readBeats(value["beatsPerCycle"], kMaxBeatsPerCycle, movement.beatsPerCycle) &&
         readCommon(value, movement);
}

bool readDimmer(const JsonValue& value, DimmerEffect& dimmer) {
  if (!hasOnlyMembers(value, {"shape", "low", "high", "hold", "fade", "pattern", "width",
                              "cyclesPerSecond", "beatsPerCycle", "followsTempo", "spread",
                              "wholeFixtures"})) {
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
         readCommon(value, dimmer) &&
         dimmer.isValid();
}

bool readGoboSteps(const JsonValue& value, Scene& scene, BeamEffect& beam) {
  if (!value.is(JsonType::Array)) return false;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    if (v.is(JsonType::String)) {
      Name name;
      if (!readGoboName(v, name) || !scene.addGobo(beam, name)) return false;
      continue;
    }
    uint32_t number = 0;
    if (beam.goboCount >= beam.gobos.size() || !readWhole(v, 0, 255, number)) return false;
    beam.gobos[beam.goboCount++].value = static_cast<uint8_t>(number);
  }
  return true;
}

// The function decides which members there are.
bool readBeamEffect(const JsonValue& value, Scene& scene, BeamEffect& beam) {
  beam = BeamEffect();
  char buffer[16];
  std::string_view function;
  if (!value["function"].getText(buffer, sizeof(buffer), function) ||
      !findCapability(function, beam.capability)) {
    return false;
  }
  if (beam.capability == Capability::Gobo) {
    uint32_t seed = 0;
    if (!hasOnlyMembers(value, {"function", "gobos", "order", "seed", "cyclesPerSecond",
                                "beatsPerCycle", "followsTempo", "spread", "wholeFixtures"}) ||
        !readGoboSteps(value["gobos"], scene, beam) ||
        !readNamed(value["order"], kGoboOrderCount, goboOrderName, beam.order) ||
        !readWhole(value["seed"], 0, 65535, seed)) {
      return false;
    }
    beam.seed = static_cast<uint16_t>(seed);
  } else if (beam.hasSteps()) {
    if (!hasOnlyMembers(value, {"function", "cyclesPerSecond", "beatsPerCycle", "followsTempo",
                                "spread", "wholeFixtures"})) {
      return false;
    }
  } else if (!hasOnlyMembers(value, {"function", "shape", "low", "high", "cyclesPerSecond",
                                     "beatsPerCycle", "followsTempo", "spread",
                                     "wholeFixtures"}) ||
             !readNamed(value["shape"], kDimmerShapeCount, dimmerShapeName, beam.shape) ||
             !readFraction(value["low"], beam.low) || !readFraction(value["high"], beam.high)) {
    return false;
  }
  return readFloat(value["cyclesPerSecond"], -kMaxCyclesPerSecond, kMaxCyclesPerSecond,
                   beam.cyclesPerSecond) &&
         readBeats(value["beatsPerCycle"], kMaxBeatsPerCycle, beam.beatsPerCycle) &&
         readCommon(value, beam) && beam.isValid();
}

bool readBase(const JsonValue& value, Scene& scene, SceneTarget& target) {
  if (!value.is(JsonType::Object)) return false;
  target.base = FixtureState();
  target.chosen = CapabilitySet();
  target.gobo = SceneTarget::kNone;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    Capability capability = Capability::Dimmer;
    if (!findCapability(v.key(), capability)) return false;
    if (capability == Capability::Gobo && v.is(JsonType::String)) {
      Name name;
      if (!readGoboName(v, name) || !scene.chooseGobo(target, name)) return false;
      continue;
    }
    uint16_t number = 0;
    if (isDiscrete(capability)) {
      uint32_t whole = 0;
      const bool isSwitch = capability == Capability::Shutter || capability == Capability::Prism;
      if (!readWhole(v, 0, isSwitch ? 1 : 255, whole)) return false;
      number = static_cast<uint16_t>(whole);
    } else if (!readFraction(v, number)) {
      return false;
    }
    target.base.set(capability, number);
    if (SceneTarget::isOptional(capability)) target.chosen.add(capability);
  }
  return true;
}

// Reads the index of an effect or null.
bool readEffect(const JsonValue& value, uint8_t count, int8_t& result) {
  if (value.is(JsonType::Null)) {
    result = SceneTarget::kNone;
    return true;
  }
  uint32_t index = 0;
  if (count == 0 || !readWhole(value, 0, count - 1U, index)) return false;
  result = static_cast<int8_t>(index);
  return true;
}

// Everything but the id.
bool readTarget(const JsonValue& value, Scene& scene, SceneTarget& target) {
  return hasOnlyMembers(value, {"group", "fixture", "base", "gradient", "gradientOffset", "movement",
                                "movementOffset", "dimmer", "dimmerOffset"}) &&
         readBase(value["base"], scene, target) &&
         readEffect(value["gradient"], scene.gradientCount, target.gradient) &&
         readOffset(value["gradientOffset"], target.gradientOffset) &&
         readEffect(value["movement"], scene.movementCount, target.movement) &&
         readOffset(value["movementOffset"], target.movementOffset) &&
         readEffect(value["dimmer"], scene.dimmerCount, target.dimmer) &&
         readOffset(value["dimmerOffset"], target.dimmerOffset);
}

bool readAutomation(const JsonValue& value, SceneAutomation& automation) {
  if (!value["enabled"].get(automation.enabled)) return false;
  // Scenes from versions 7 and 8 have a range of tempos instead, which nobody
  // uses anymore. They fit all music.
  if (hasOnlyMembers(value, {"enabled", "minBpm", "maxBpm"})) return true;
  const JsonValue energy = value["energy"];
  if (!hasOnlyMembers(value, {"enabled", "energy"}) || !energy.is(JsonType::Array)) return false;
  automation.energy = {};
  for (JsonValue v = energy.first(); v.exists(); v = v.next()) {
    EnergyLevel level = EnergyLevel::Calm;
    if (!readNamed(v, kEnergyLevelCount, energyLevelName, level)) return false;
    bool& fits = automation.energy[static_cast<size_t>(level)];
    if (fits) return false;
    fits = true;
  }
  return automation.isValid();
}

bool readTargets(const JsonValue& value, const Show& show, bool skipUnknown, Scene& scene,
                 JsonProblem& problem) {
  if (!value.is(JsonType::Array)) return fail(problem, "targets");
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    if (scene.targetCount >= scene.targets.size()) return fail(problem, "targets");
    SceneTarget& target = scene.targets[scene.targetCount];
    target.isGroup = v["group"].exists();
    const bool isFixture = v["fixture"].exists();
    if (target.isGroup == isFixture || !readTarget(v, scene, target) ||
        !v[target.isGroup ? "group" : "fixture"].get(target.id)) {
      return fail(problem, "targets");
    }
    const size_t index =
        target.isGroup ? show.findGroup(target.id) : show.findControllable(target.id);
    if (index == Show::kNotFound) {
      if (skipUnknown) continue;
      return fail(problem, "targets", target.isGroup ? "unknown_group" : "unknown_fixture");
    }
    ++scene.targetCount;
  }
  return true;
}

void writeEffect(JsonWriter& json, std::string_view name, std::string_view offsetName, int8_t index,
                 uint32_t offset) {
  json.key(name);
  if (index == SceneTarget::kNone) {
    json.null();
  } else {
    json.value(static_cast<uint32_t>(index));
  }
  json.member(offsetName, rounded(static_cast<double>(offset) / kCycle));
}

}  // namespace

bool readScenePart(const JsonValue& value, ScenePart& part) {
  return readNamed(value, kScenePartCount, scenePartName, part);
}

std::string_view energyLevelName(EnergyLevel level) {
  switch (level) {
    case EnergyLevel::Calm:
      return "calm";
    case EnergyLevel::Normal:
      return "normal";
    case EnergyLevel::Strong:
      return "strong";
  }
  return {};
}

std::string_view scenePartName(ScenePart part) {
  switch (part) {
    case ScenePart::Color:
      return "color";
    case ScenePart::Brightness:
      return "brightness";
    case ScenePart::Movement:
      return "movement";
    case ScenePart::Beam:
      return "beam";
  }
  return {};
}

std::string_view spreadName(Spread spread) {
  switch (spread) {
    case Spread::Same:
      return "same";
    case Spread::Row:
      return "row";
    case Spread::Center:
      return "center";
    case Spread::Alternate:
      return "alternate";
    case Spread::Random:
      return "random";
  }
  return {};
}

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

std::string_view goboOrderName(GoboOrder order) {
  switch (order) {
    case GoboOrder::Forward:
      return "forward";
    case GoboOrder::Bounce:
      return "bounce";
    case GoboOrder::Random:
      return "random";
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
      "uv",     "pan", "tilt",  "colorWheel", "gobo", "shutter",
      "zoom",   "focus", "iris", "frost", "goboRotation", "prism", "prismRotation",
      "colorTemperature"};
  return kNames[static_cast<size_t>(capability)];
}

std::string_view channelName(const ChannelMapping& mapping) {
  if (!mapping.isFilter) return capabilityName(mapping.capability);
  return kFilterNames[static_cast<size_t>(mapping.capability) -
                      static_cast<size_t>(Capability::Red)];
}

// --- Fixtures ---

namespace {

// Only for the functions that the fixture has.
void writeBeam(JsonWriter& json, const FixtureProfile& profile, CapabilitySet used) {
  json.key("beam").beginObject();
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (!isBeam(capability) || !used.has(capability)) continue;
    const BeamRange& range = profile.beam[capability];
    json.key(capabilityName(capability))
        .beginObject()
        .member("low", uint32_t{range.low})
        .member("high", uint32_t{range.high});
    if (isRotation(capability)) json.member("stop", uint32_t{range.stop});
    if (hasOwnRest(capability)) json.member("rest", toFraction(range.rest));
    json.endObject();
  }
  json.endObject();
}

CapabilitySet beamOf(const FixtureProfile& profile) {
  CapabilitySet result;
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    if (isBeam(profile.mappings[i].capability)) result.add(profile.mappings[i].capability);
  }
  return result;
}

// Fixtures without names for their gobos do not have them.
bool readGobos(const JsonValue& value, FixtureProfile& profile) {
  if (!value.exists()) return true;
  if (!value.is(JsonType::Array)) return false;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    if (profile.goboCount >= profile.gobos.size()) return false;
    Gobo& gobo = profile.gobos[profile.goboCount++];
    uint32_t number = 0;
    if (!hasOnlyMembers(v, {"name", "value"}) || !readGoboName(v["name"], gobo.name) ||
        !readWhole(v["value"], 0, 255, number)) {
      return false;
    }
    gobo.value = static_cast<uint8_t>(number);
  }
  return profile.isValid();  // no name twice, and there is a channel
}

// Functions without values keep the usual ones.
bool readBeam(const JsonValue& value, FixtureProfile& profile) {
  if (!value.exists()) return true;
  if (!value.is(JsonType::Object)) return false;
  const CapabilitySet used = beamOf(profile);
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    Capability capability = Capability::Dimmer;
    if (!findCapability(v.key(), capability) || !isBeam(capability) || !used.has(capability) ||
        !hasOnlyMembers(v, {"low", "high", "stop", "rest"}) ||
        v["stop"].exists() != isRotation(capability) ||
        v["rest"].exists() != hasOwnRest(capability)) {
      return false;
    }
    BeamRange& range = profile.beam[capability];
    const std::pair<std::string_view, uint8_t*> fields[] = {
        {"low", &range.low}, {"high", &range.high}, {"stop", &range.stop}};
    for (const auto& [name, field] : fields) {
      uint32_t number = 0;
      if (name == "stop" && !isRotation(capability)) continue;
      if (!readWhole(v[name], 0, 255, number)) return false;
      *field = static_cast<uint8_t>(number);
    }
    if (hasOwnRest(capability) && !readFraction(v["rest"], range.rest)) return false;
  }
  return true;
}

}  // namespace

void writeFixture(JsonWriter& json, const Show& show, size_t fixture) {
  const FixtureProfile& profile = show.patch.profile(fixture);
  SectionInfos sections;
  for (size_t i = 0; i < profile.sectionCount; ++i) {
    const FixtureInfo& info = show.fixtures[show.patch.section(fixture, i)];
    sections[i] = {info.id, info.section};
  }
  writeFixture(json, show.fixtures[fixture], profile, show.patch.address(fixture), sections);
}

void writeFixture(JsonWriter& json, const FixtureInfo& info, const FixtureProfile& profile,
                  DmxAddress address, const SectionInfos& sections) {
  const bool hasSections = profile.sectionCount > 1;
  json.beginObject()
      .member("id", info.id)
      .member("revision", info.revision)
      .member("name", info.name.view())
      .member("address", uint32_t{address.number()})
      .member("footprint", uint32_t{profile.footprint})
      .member("shutterOpen", uint32_t{profile.shutterOpen})
      .member("shutterClosed", uint32_t{profile.shutterClosed})
      .member("dimmerOff", uint32_t{profile.dimmer.off})
      .member("dimmerLow", uint32_t{profile.dimmer.low})
      .member("dimmerHigh", uint32_t{profile.dimmer.high})
      .member("panRange", uint32_t{profile.motion.pan})
      .member("tiltRange", uint32_t{profile.motion.tilt});
  const CapabilitySet beam = beamOf(profile);
  if (!beam.isEmpty()) writeBeam(json, profile, beam);
  if (profile.goboCount > 0) {
    json.key("gobos").beginArray();
    for (size_t i = 0; i < profile.goboCount; ++i) {
      json.beginObject()
          .member("name", profile.gobos[i].name.view())
          .member("value", uint32_t{profile.gobos[i].value})
          .endObject();
    }
    json.endArray();
  }
  if (hasSections) {
    json.key("sections").beginArray();
    for (size_t i = 0; i < profile.sectionCount; ++i) {
      json.beginObject()
          .member("id", sections[i].id)
          .member("name", sections[i].name.view())
          .endObject();
    }
    json.endArray();
  }
  json.key("channels").beginArray();
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    // Like in manuals, the channels of a fixture count from 1.
    const ChannelMapping& mapping = profile.mappings[i];
    json.beginObject()
        .member("type", channelName(mapping))
        .member("channel", static_cast<uint32_t>(mapping.offset + 1));
    if (mapping.fineOffset != ChannelMapping::kNoFine) {
      json.member("fine", static_cast<uint32_t>(mapping.fineOffset) + 1U);
    }
    // Without it, the channel acts on all sections.
    if (hasSections && mapping.section != ChannelMapping::kShared) {
      json.member("section", uint32_t{mapping.section} + 1U);
    }
    json.endObject();
  }
  for (size_t i = 0; i < profile.fixedCount; ++i) {
    const FixedChannel& fixed = profile.fixedChannels[i];
    json.beginObject()
        .member("type", kFixed)
        .member("channel", static_cast<uint32_t>(fixed.offset + 1))
        .member("value", uint32_t{fixed.value})
        .endObject();
  }
  json.endArray().endObject();
}

namespace {

bool readSections(const JsonValue& value, FixtureDraft& draft) {
  draft.sections = {};
  draft.profile.sectionCount = 1;
  if (!value.exists()) return true;
  if (!value.is(JsonType::Array) || value.size() < 2 || value.size() > kMaxSections) return false;
  size_t count = 0;
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    SectionInfo& section = draft.sections[count++];
    if (!hasOnlyMembers(v, {"id", "name"})) return false;
    if (v["id"].exists() && !v["id"].get(section.id)) return false;
    char buffer[kNameBuffer];
    std::string_view name;
    if (!v["name"].getText(buffer, sizeof(buffer), name)) return false;
    if (!name.empty() && !section.name.set(name)) return false;
  }
  draft.profile.sectionCount = static_cast<uint8_t>(count);
  return true;
}

}  // namespace

bool readFixture(const JsonValue& value, FixtureDraft& draft, JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "address", "footprint", "shutterOpen",
                              "shutterClosed", "dimmerOff", "dimmerLow", "dimmerHigh", "panRange",
                              "tiltRange", "beam", "gobos", "sections", "channels"})) {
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

  // Fixtures from version 11 do not have them.
  const std::pair<std::string_view, uint8_t*> dimmer[] = {{"dimmerOff", &profile.dimmer.off},
                                                          {"dimmerLow", &profile.dimmer.low},
                                                          {"dimmerHigh", &profile.dimmer.high}};
  for (const auto& [name, field] : dimmer) {
    if (!value[name].exists()) continue;
    if (!readWhole(value[name], 0, 255, number)) return fail(problem, name);
    *field = static_cast<uint8_t>(number);
  }

  // Fixtures from version 9 do not have them.
  const std::pair<std::string_view, uint16_t*> ranges[] = {{"panRange", &profile.motion.pan},
                                                           {"tiltRange", &profile.motion.tilt}};
  for (const auto& [name, range] : ranges) {
    if (!value[name].exists()) continue;
    if (!readWhole(value[name], MotionRange::kMin, MotionRange::kMax, number)) {
      return fail(problem, name);
    }
    *range = static_cast<uint16_t>(number);
  }

  if (!readSections(value["sections"], draft)) return fail(problem, "sections");
  const bool hasSections = profile.sectionCount > 1;

  const JsonValue channels = value["channels"];
  if (!channels.is(JsonType::Array)) return fail(problem, "channels");
  for (JsonValue v = channels.first(); v.exists(); v = v.next()) {
    char buffer[16];
    std::string_view type;
    if (!v["type"].getText(buffer, sizeof(buffer), type) ||
        !readWhole(v["channel"], 1, kUniverseSize, number)) {
      return fail(problem, "channels");
    }
    const auto offset = static_cast<uint16_t>(number - 1);
    if (type == kFixed) {
      if (profile.fixedCount >= profile.fixedChannels.size() ||
          !hasOnlyMembers(v, {"type", "channel", "value"}) ||
          !readWhole(v["value"], 0, 255, number)) {
        return fail(problem, "channels");
      }
      profile.fixedChannels[profile.fixedCount++] = {offset, static_cast<uint8_t>(number)};
      continue;
    }
    if (profile.mappingCount >= profile.mappings.size() ||
        !hasOnlyMembers(v, {"type", "channel", "fine", "section"})) {
      return fail(problem, "channels");
    }
    ChannelMapping& mapping = profile.mappings[profile.mappingCount++];
    if (!findFunction(type, mapping)) return fail(problem, "channels");
    mapping.offset = offset;
    if (hasSections) mapping.section = ChannelMapping::kShared;
    if (v["section"].exists()) {
      if (!hasSections || !readWhole(v["section"], 1, profile.sectionCount, number)) {
        return fail(problem, "channels");
      }
      mapping.section = static_cast<uint8_t>(number - 1);
    }
    if (v["fine"].exists()) {
      if (!readWhole(v["fine"], 1, kUniverseSize, number)) return fail(problem, "channels");
      mapping.fineOffset = static_cast<int16_t>(number - 1);
    }
  }
  if (!profile.isValid()) return fail(problem, "channels");
  if (!readBeam(value["beam"], profile)) return fail(problem, "beam");
  return readGobos(value["gobos"], profile) || fail(problem, "gobos");
}

// --- Scenes ---

void writeParts(JsonWriter& json, const PartSet& parts) {
  json.beginArray();
  for (size_t i = 0; i < parts.size(); ++i) {
    if (parts[i]) json.value(scenePartName(static_cast<ScenePart>(i)));
  }
  json.endArray();
}

bool readParts(const JsonValue& value, PartSet& parts) {
  if (!value.is(JsonType::Array)) return false;
  parts = {};
  for (JsonValue v = value.first(); v.exists(); v = v.next()) {
    ScenePart part = ScenePart::Color;
    if (!readScenePart(v, part) || parts[static_cast<size_t>(part)]) return false;
    parts[static_cast<size_t>(part)] = true;
  }
  return true;
}

void writeAutomation(JsonWriter& json, const SceneAutomation& automation) {
  json.key("automation")
      .beginObject()
      .member("enabled", automation.enabled)
      .key("energy")
      .beginArray();
  for (size_t i = 0; i < kEnergyLevelCount; ++i) {
    if (automation.energy[i]) json.value(energyLevelName(static_cast<EnergyLevel>(i)));
  }
  json.endArray().endObject();
}

void writeScene(JsonWriter& json, const SceneInfo& info, const Scene& scene) {
  json.beginObject()
      .member("id", info.id)
      .member("revision", info.revision)
      .member("name", scene.name.view());
  writeParts(json.key("parts"), scene.parts);
  json.member("fadeMs", scene.fadeMs).member("fadeBeats", uint32_t{scene.fadeBeats});
  writeAutomation(json, scene.automation);

  json.key("gradients").beginArray();
  for (size_t i = 0; i < scene.gradientCount; ++i) {
    const ColorGradient& gradient = scene.gradients[i];
    json.beginObject().key("colors").beginArray();
    for (size_t k = 0; k < gradient.colorCount; ++k) writeColor(json, gradient.colors[k]);
    json.endArray()
        .member("cyclesPerSecond", gradient.cyclesPerSecond)
        .member("beatsPerColor", uint32_t{gradient.beatsPerColor});
    writeCommon(json, gradient);
    json.endObject();
  }
  json.endArray().key("movements").beginArray();
  for (size_t i = 0; i < scene.movementCount; ++i) {
    const Movement& movement = scene.movements[i];
    json.beginObject().member("shape", movementShapeName(movement.shape));
    writeDegrees(json.key("center"), movement.center.pan, movement.center.tilt);
    writeDegrees(json.key("size"), movement.width, movement.height);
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
        .member("beatsPerCycle", uint32_t{movement.beatsPerCycle});
    writeCommon(json, movement);
    json.endObject();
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
        .member("beatsPerCycle", uint32_t{dimmer.beatsPerCycle});
    writeCommon(json, dimmer);
    json.endObject();
  }

  json.endArray().key("beams").beginArray();
  for (size_t i = 0; i < scene.beamCount; ++i) {
    const BeamEffect& beam = scene.beams[i];
    json.beginObject().member("function", capabilityName(beam.capability));
    if (beam.capability == Capability::Gobo) {
      json.key("gobos").beginArray();
      for (size_t k = 0; k < beam.goboCount; ++k) {
        const BeamEffect::GoboStep& step = beam.gobos[k];
        if (step.name == SceneTarget::kNone) {
          json.value(uint32_t{step.value});
        } else {
          json.value(scene.gobos[static_cast<size_t>(step.name)].view());
        }
      }
      json.endArray()
          .member("order", goboOrderName(beam.order))
          .member("seed", uint32_t{beam.seed});
    } else if (!beam.hasSteps()) {
      json.member("shape", dimmerShapeName(beam.shape))
          .member("low", toFraction(beam.low))
          .member("high", toFraction(beam.high));
    }
    json.member("cyclesPerSecond", beam.cyclesPerSecond)
        .member("beatsPerCycle", uint32_t{beam.beatsPerCycle});
    writeCommon(json, beam);
    json.endObject();
  }

  json.endArray().key("targets").beginArray();
  const FixtureState defaults;
  for (size_t i = 0; i < scene.targetCount; ++i) {
    const SceneTarget& target = scene.targets[i];
    json.beginObject().member(target.isGroup ? "group" : "fixture", target.id);
    json.key("base").beginObject();
    for (size_t k = 0; k < kCapabilityCount; ++k) {
      const auto capability = static_cast<Capability>(k);
      if (capability == Capability::Gobo && target.gobo != SceneTarget::kNone) {
        json.member("gobo", scene.gobos[static_cast<size_t>(target.gobo)].view());
        continue;
      }
      const uint16_t value = target.base.get(capability);
      if (value == defaults.get(capability) && !target.chosen.has(capability)) continue;
      if (isDiscrete(capability)) {
        json.member(capabilityName(capability), uint32_t{value});
      } else {
        json.member(capabilityName(capability), toFraction(value));
      }
    }
    json.endObject();
    writeEffect(json, "gradient", "gradientOffset", target.gradient, target.gradientOffset);
    writeEffect(json, "movement", "movementOffset", target.movement, target.movementOffset);
    writeEffect(json, "dimmer", "dimmerOffset", target.dimmer, target.dimmerOffset);
    json.endObject();
  }
  json.endArray().endObject();
}

bool readScene(const JsonValue& value, const Show& show, bool skipUnknown, Scene& scene,
               JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "parts", "fadeMs", "fadeBeats", "automation",
                              "gradients", "movements", "dimmers", "beams", "targets"})) {
    return fail(problem, {}, "unknown_field");
  }
  scene.targetCount = scene.gradientCount = scene.movementCount = scene.dimmerCount = 0;
  scene.beamCount = scene.goboCount = 0;
  if (!readName(value["name"], scene.name)) return fail(problem, "name");
  if (!readWhole(value["fadeMs"], 0, kMaxFadeMs, scene.fadeMs)) return fail(problem, "fadeMs");
  if (!readBeats(value["fadeBeats"], kMaxBeats, scene.fadeBeats)) return fail(problem, "fadeBeats");
  // Scenes from version 6 do not have it.
  scene.automation = {};
  if (value["automation"].exists() && !readAutomation(value["automation"], scene.automation)) {
    return fail(problem, "automation");
  }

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
  const JsonValue dimmers = value["dimmers"];
  if (!dimmers.is(JsonType::Array)) return fail(problem, "dimmers");
  for (JsonValue v = dimmers.first(); v.exists(); v = v.next()) {
    if (scene.dimmerCount >= scene.dimmers.size() ||
        !readDimmer(v, scene.dimmers[scene.dimmerCount])) {
      return fail(problem, "dimmers");
    }
    ++scene.dimmerCount;
  }
  // Scenes from version 16 do not have them.
  const JsonValue beams = value["beams"];
  if (beams.exists() && !beams.is(JsonType::Array)) return fail(problem, "beams");
  for (JsonValue v = beams.first(); v.exists(); v = v.next()) {
    if (scene.beamCount >= scene.beams.size() ||
        !readBeamEffect(v, scene, scene.beams[scene.beamCount])) {
      return fail(problem, "beams");
    }
    const Capability function = scene.beams[scene.beamCount].capability;
    for (size_t i = 0; i < scene.beamCount; ++i) {
      if (scene.beams[i].capability == function) return fail(problem, "beams");
    }
    ++scene.beamCount;
  }

  if (!readParts(value["parts"], scene.parts)) return fail(problem, "parts");
  if (!readTargets(value["targets"], show, skipUnknown, scene, problem)) return false;
  // Until version 14, the gobo belonged to the color.
  const bool hasGobo = std::any_of(
      scene.targets.begin(), scene.targets.begin() + scene.targetCount,
      [](const SceneTarget& target) { return target.base.get(Capability::Gobo) != 0; });
  if (scene.controls(ScenePart::Color) && hasGobo) scene.control(ScenePart::Beam);
  return scene.isValid() || fail(problem, "targets");
}

void writeLayers(JsonWriter& json, const LayerTable::Row& row) {
  for (const uint32_t scene : row) {
    if (scene == LayerTable::kNone) {
      json.null();
    } else {
      json.value(scene == LayerTable::kOff ? 0U : scene);
    }
  }
}

// --- Audio ---

void writeAudioSource(JsonWriter& json, const AudioSource& source) {
  if (source.id.isEmpty()) {
    json.null();
    return;
  }
  json.beginObject()
      .member("id", source.id.view())
      .member("name", source.name.view())
      .member("kind", source.kind == AudioSourceKind::Input ? "input" : "playback")
      .endObject();
}

bool readAudioSource(const JsonValue& value, AudioSource& source) {
  if (value.is(JsonType::Null)) {
    source = {};
    return true;
  }
  std::array<char, AudioText::kMaxBytes> buffer{};
  std::string_view text;
  AudioSource result;
  if (!value["id"].getText(buffer.data(), buffer.size(), text) || !result.id.set(text)) return false;
  if (!value["name"].getText(buffer.data(), buffer.size(), text) || !result.name.set(text)) {
    return false;
  }
  if (!value["kind"].getText(buffer.data(), buffer.size(), text)) return false;
  if (text != "input" && text != "playback") return false;
  result.kind = text == "input" ? AudioSourceKind::Input : AudioSourceKind::Playback;
  source = result;
  return true;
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

bool readGroup(const JsonValue& value, const Show& show, bool skipUnknown,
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
    const size_t fixture = show.findControllable(id);
    if (fixture == Show::kNotFound) {
      if (skipUnknown) continue;
      return fail(problem, "fixtures", "unknown_fixture");
    }
    if (!group.add(fixture)) return fail(problem, "fixtures");
  }
  return true;
}

// --- Switches ---

std::string_view switchModeName(SwitchMode mode) {
  return mode == SwitchMode::Toggle ? "toggle" : "momentary";
}

void writeSwitch(JsonWriter& json, const ShowSwitch& entry) {
  json.beginObject()
      .member("id", entry.id)
      .member("revision", entry.revision)
      .member("name", entry.name.view())
      .member("mode", switchModeName(entry.mode))
      .key("channels")
      .beginArray();
  for (size_t i = 0; i < entry.channelCount; ++i) {
    const SwitchChannel& channel = entry.channels[i];
    json.beginObject()
        .member("fixture", channel.fixtureId)
        .member("channel", static_cast<uint32_t>(channel.offset + 1))
        .member("value", uint32_t{channel.value})
        .endObject();
  }
  json.endArray().endObject();
}

namespace {

bool readSwitchMode(const JsonValue& value, SwitchMode& result) {
  char buffer[16];
  std::string_view name;
  if (!value.getText(buffer, sizeof(buffer), name)) return false;
  for (const SwitchMode mode : {SwitchMode::Toggle, SwitchMode::Momentary}) {
    if (name != switchModeName(mode)) continue;
    result = mode;
    return true;
  }
  return false;
}

}  // namespace

bool readSwitch(const JsonValue& value, const Show& show, bool skipUnknown, ShowSwitch& entry,
                JsonProblem& problem) {
  if (!hasOnlyMembers(value, {"id", "revision", "name", "mode", "channels"})) {
    return fail(problem, {}, "unknown_field");
  }
  if (!readName(value["name"], entry.name)) return fail(problem, "name");
  if (!readSwitchMode(value["mode"], entry.mode)) return fail(problem, "mode");
  entry.channelCount = 0;
  const JsonValue channels = value["channels"];
  if (!channels.is(JsonType::Array)) return fail(problem, "channels");
  for (JsonValue v = channels.first(); v.exists(); v = v.next()) {
    SwitchChannel channel;
    uint32_t number = 0;
    uint32_t dmxValue = 0;
    if (!hasOnlyMembers(v, {"fixture", "channel", "value"}) ||
        !v["fixture"].get(channel.fixtureId) ||
        !readWhole(v["channel"], 1, kUniverseSize, number) ||
        !readWhole(v["value"], 0, 255, dmxValue)) {
      return fail(problem, "channels");
    }
    const size_t fixture = show.findFixture(channel.fixtureId);
    if (fixture == Show::kNotFound || !show.patch.isFixture(fixture)) {
      if (skipUnknown) continue;
      return fail(problem, "channels", "unknown_fixture");
    }
    channel.offset = static_cast<uint16_t>(number - 1);
    channel.value = static_cast<uint8_t>(dmxValue);
    if (!entry.add(channel)) return fail(problem, "channels");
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
      .endObject()
      .key("automation")
      .beginObject()
      .member("minLookMs", config.automation.minLookMs)
      .member("maxLookMs", config.automation.maxLookMs)
      .member("variationMs", config.automation.variationMs)
      .member("minSoundChange", config.automation.minSoundChange)
      .member("followEnergy", config.automation.followEnergy)
      .endObject();
  json.endObject();
}

bool readSettings(const JsonValue& value, EngineConfig& config, JsonProblem& problem) {
  const JsonValue tempo = value["tempoSpeed"];
  if (!hasOnlyMembers(value, {"revision", "maxFlashHz", "tempoSpeed", "automation"})) {
    return fail(problem, {}, "unknown_field");
  }
  if (!hasOnlyMembers(tempo, {"enabled", "referenceBpm", "minFactor", "maxFactor", "minConfidence",
                              "smoothingMs"})) {
    return fail(problem, "tempoSpeed");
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

  // Settings from version 6 do not have it.
  const JsonValue automation = value["automation"];
  AutomationConfig& times = config.automation;
  times = {};
  if (!automation.exists()) return true;
  constexpr uint32_t kShortest = AutomationConfig::kShortestMs;
  constexpr uint32_t kLongest = AutomationConfig::kLongestMs;
  if (!hasOnlyMembers(automation, {"minLookMs", "maxLookMs", "variationMs", "minSoundChange",
                                   "followEnergy"})) {
    return fail(problem, "automation");
  }
  if (!readWhole(automation["minLookMs"], kShortest, kLongest, times.minLookMs)) {
    return fail(problem, "minLookMs");
  }
  if (!readWhole(automation["maxLookMs"], times.minLookMs, kLongest, times.maxLookMs)) {
    return fail(problem, "maxLookMs");
  }
  if (!readWhole(automation["variationMs"], 0, kLongest, times.variationMs) ||
      (times.variationMs > 0 && times.variationMs < kShortest)) {
    return fail(problem, "variationMs");
  }
  // Settings from the first version of the automation do not have it.
  if (automation["minSoundChange"].exists() &&
      !readFloat(automation["minSoundChange"], 0.0F, 1.0F, times.minSoundChange)) {
    return fail(problem, "minSoundChange");
  }
  // Settings from version 8 do not have it.
  if (automation["followEnergy"].exists() && !automation["followEnergy"].get(times.followEnergy)) {
    return fail(problem, "followEnergy");
  }
  return true;
}

}  // namespace uniglow

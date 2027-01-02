// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <string_view>

#include "uniglow/audio.h"
#include "uniglow/json.h"
#include "uniglow/layers.h"
#include "uniglow/show.h"

namespace uniglow {

// The JSON format of the show, used by the API and for storage.

// What is wrong with a document. Both texts are literals.
struct JsonProblem {
  std::string_view code;
  std::string_view field;
};

// Name of a capability in JSON, for example "red".
std::string_view capabilityName(Capability capability);

// Name of what a channel does in JSON. That of a filter is its color, for
// example "cyan" if it takes red away.
std::string_view channelName(const ChannelMapping& mapping);

// Name of a part in JSON, for example "color", and the other way round.
std::string_view scenePartName(ScenePart part);
std::string_view energyLevelName(EnergyLevel level);
bool readScenePart(const JsonValue& value, ScenePart& part);

// Name of a switch mode in JSON, for example "toggle".
std::string_view switchModeName(SwitchMode mode);

// Name of a spread in JSON, for example "center".
std::string_view spreadName(Spread spread);

// Name of a movement shape in JSON, for example "circle".
std::string_view movementShapeName(MovementShape shape);

// Names of a brightness effect in JSON, for example "sine" and "forward".
std::string_view dimmerShapeName(DimmerShape shape);
std::string_view chasePatternName(ChasePattern pattern);
std::string_view goboOrderName(GoboOrder order);

// With all its sections, not for single ones.
void writeFixture(JsonWriter& json, const Show& show, size_t fixture);
void writeScene(JsonWriter& json, const SceneInfo& info, const Scene& scene);
// The names of some parts as an array.
void writeParts(JsonWriter& json, const PartSet& parts);
bool readParts(const JsonValue& value, PartSet& parts);
// Only the member "automation".
void writeAutomation(JsonWriter& json, const SceneAutomation& automation);
void writeGroup(JsonWriter& json, const Show& show, const GroupInfo& info,
                const FixtureGroup& group);
void writeSwitch(JsonWriter& json, const ShowSwitch& entry);
void writeSettings(JsonWriter& json, const EngineConfig& config, uint32_t revision);

// The layers of a fixture as three values: the id of a scene, 0 for "off" or
// null for nothing.
void writeLayers(JsonWriter& json, const LayerTable::Row& row);

// Null stands for the simulation, a source without an id.
void writeAudioSource(JsonWriter& json, const AudioSource& source);
bool readAudioSource(const JsonValue& value, AudioSource& source);

// For a fixture that is not part of a show yet.
void writeFixture(JsonWriter& json, const FixtureInfo& info, const FixtureProfile& profile,
                  DmxAddress address, const SectionInfos& sections);

// Read a complete document. Unknown members are errors. "id" and "revision" are
// allowed, but not read, except for the ids of sections. On failure, the result
// is not usable.
bool readFixture(const JsonValue& value, FixtureDraft& draft, JsonProblem& problem);
bool readSettings(const JsonValue& value, EngineConfig& config, JsonProblem& problem);

// Scenes, groups and switches refer to others by id. A stored one may refer to something
// that no longer exists. With skipUnknown, that part is ignored.
bool readScene(const JsonValue& value, const Show& show, bool skipUnknown, Scene& scene,
               JsonProblem& problem);
bool readGroup(const JsonValue& value, const Show& show, bool skipUnknown, FixtureGroup& group,
               JsonProblem& problem);
bool readSwitch(const JsonValue& value, const Show& show, bool skipUnknown, ShowSwitch& entry,
                JsonProblem& problem);

// True if the object has no other members than these.
bool hasOnlyMembers(const JsonValue& object, std::initializer_list<std::string_view> names);

}  // namespace uniglow

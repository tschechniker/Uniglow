// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <initializer_list>
#include <string_view>

#include "uniglow/json.h"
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

// Name of a movement shape in JSON, for example "circle".
std::string_view movementShapeName(MovementShape shape);

// Names of a brightness effect in JSON, for example "sine" and "forward".
std::string_view dimmerShapeName(DimmerShape shape);
std::string_view chasePatternName(ChasePattern pattern);

void writeFixture(JsonWriter& json, const Show& show, size_t fixture);
void writeScene(JsonWriter& json, const Show& show, const SceneInfo& info, const Scene& scene);
void writeGroup(JsonWriter& json, const Show& show, const GroupInfo& info,
                const FixtureGroup& group);
void writeSettings(JsonWriter& json, const EngineConfig& config, uint32_t revision);

// For a fixture that is not part of a show yet.
void writeFixture(JsonWriter& json, const FixtureInfo& info, const FixtureProfile& profile,
                  DmxAddress address);

// Read a complete document. Unknown members are errors. "id" and "revision" are
// allowed, but not read. On failure, the result is not usable.
bool readFixture(const JsonValue& value, FixtureDraft& draft, JsonProblem& problem);
bool readSettings(const JsonValue& value, EngineConfig& config, JsonProblem& problem);

// Scenes and groups refer to fixtures by id. A stored one may refer to a fixture
// that no longer exists. With skipUnknownFixtures, that part is ignored.
bool readScene(const JsonValue& value, const Show& show, bool skipUnknownFixtures, Scene& scene,
               JsonProblem& problem);
bool readGroup(const JsonValue& value, const Show& show, bool skipUnknownFixtures,
               FixtureGroup& group, JsonProblem& problem);

// True if the object has no other members than these.
bool hasOnlyMembers(const JsonValue& object, std::initializer_list<std::string_view> names);

}  // namespace uniglow

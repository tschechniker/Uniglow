// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "uniglow/controller.h"
#include "uniglow/http.h"
#include "uniglow/json.h"
#include "uniglow/show_json.h"

namespace uniglow {

// The body points into the text buffer of the controller. It is valid until the
// next call of the Api or until the controller saves something.
struct ApiResponse {
  uint16_t status = 200;
  std::string_view body;  // JSON
};

// Answers requests below /api/, independent of the server that receives them.
// Must only be used by the API thread. Takes about 40 KB.
class Api {
 public:
  static constexpr size_t kMaxResponseBytes = Controller::kTextBytes;

  explicit Api(Controller& controller) : controller_(controller) {}

  // Tells browsers that the server accepts new firmware.
  void setUpdatable() { isUpdatable_ = true; }

  static bool handlesPath(std::string_view path) { return path.substr(0, 5) == "/api/"; }
  ApiResponse handle(const HttpRequest& request, std::string_view body);

  // An error in the same format, for problems that the server detects.
  ApiResponse error(uint16_t status, std::string_view code, std::string_view field = {});

  // Content of the live events.
  void writeState(JsonWriter& json) const;
  void writeFrame(JsonWriter& json);
  void writeDmx(JsonWriter& json);

 private:
  ApiResponse handleState(const HttpRequest& request, std::string_view body);
  ApiResponse handleLayers(const HttpRequest& request, std::string_view body);
  ApiResponse handleNextLook(const HttpRequest& request, std::string_view body);
  ApiResponse handleSimulation(const HttpRequest& request, std::string_view body);
  ApiResponse handleAudioSources(const HttpRequest& request);
  ApiResponse handleAudioSource(const HttpRequest& request, std::string_view body);
  ApiResponse handleSettings(const HttpRequest& request, std::string_view body);
  ApiResponse handleScenes(const HttpRequest& request, std::string_view body);
  ApiResponse handleScene(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse handleFixtures(const HttpRequest& request, std::string_view body);
  ApiResponse handleFixture(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse handleGroups(const HttpRequest& request, std::string_view body);
  ApiResponse handleGroup(const HttpRequest& request, std::string_view body, uint32_t id);

  ApiResponse handleSwitches(const HttpRequest& request, std::string_view body);
  ApiResponse handleSwitch(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse handleSwitchState(const HttpRequest& request, std::string_view body, uint32_t id);

  ApiResponse handleCheck(const HttpRequest& request, std::string_view body, std::string_view list);

  ApiResponse saveScene(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse saveFixture(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse saveGroup(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse saveSwitch(const HttpRequest& request, std::string_view body, uint32_t id);
  ApiResponse listScenes();
  ApiResponse listFixtures();
  ApiResponse handleGobos(const HttpRequest& request);
  ApiResponse listGroups();
  ApiResponse listSwitches();
  ApiResponse showScene(uint32_t id, uint16_t status = 200);
  ApiResponse showFixture(uint32_t id, uint16_t status = 200);
  ApiResponse showGroup(uint32_t id, uint16_t status = 200);
  ApiResponse showSwitch(uint32_t id, uint16_t status = 200);
  ApiResponse showState();
  ApiResponse showEffects();

  ApiResponse finish(const JsonWriter& json, uint16_t status = 200);
  ApiResponse editError(EditResult result);
  ApiResponse done();
  bool parseBody(const HttpRequest& request, std::string_view body, ApiResponse& problem);
  JsonWriter writer() { return JsonWriter(controller_.textBuffer(), kMaxResponseBytes); }

  Controller& controller_;
  JsonDocument document_;
  FrameSnapshot frame_;
  FixtureDraft fixtureDraft_;
  Scene sceneDraft_;
  bool isUpdatable_ = false;
};

}  // namespace uniglow

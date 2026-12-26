// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "uniglow/controller.h"
#include "uniglow/http.h"
#include "uniglow/json.h"

namespace uniglow {

// The body points into the Api object and is valid until the next call.
struct ApiResponse {
  uint16_t status = 200;
  std::string_view body;  // JSON
};

// Answers requests below /api/, independent of the server that receives them.
// Must only be used by the API thread. Takes about 70 KB.
class Api {
 public:
  static constexpr size_t kMaxResponseBytes = 32 * 1024;

  explicit Api(Controller& controller) : controller_(controller) {}

  static bool handlesPath(std::string_view path) { return path.substr(0, 5) == "/api/"; }
  ApiResponse handle(const HttpRequest& request, std::string_view body);

  // An error in the same format, for problems that the server detects.
  ApiResponse error(uint16_t status, std::string_view code, std::string_view field = {});

  // Content of the live events.
  void writeState(JsonWriter& json) const;
  void writeFrame(JsonWriter& json);

 private:
  ApiResponse handleState(const HttpRequest& request, std::string_view body);
  ApiResponse listScenes();
  ApiResponse listFixtures();
  ApiResponse finish(const JsonWriter& json, uint16_t status = 200);
  ApiResponse parseBody(const HttpRequest& request, std::string_view body);
  JsonWriter writer() { return JsonWriter(response_.data(), response_.size()); }

  Controller& controller_;
  JsonDocument document_;
  FrameSnapshot frame_;
  std::array<char, kMaxResponseBytes> response_{};
};

// Name of a capability in JSON, for example "red".
std::string_view capabilityName(Capability capability);

}  // namespace uniglow

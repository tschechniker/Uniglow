// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>

#include "uniglow/engine.h"

namespace uniglow {

// Example fixtures, scenes and music. Used by the native demo and, until there
// is a configuration, by the ESP32 firmware.
class DemoShow {
 public:
  static constexpr uint32_t kFrameMs = 25;  // 40 frames per second
  static constexpr size_t kUsedChannels = 34;

  DemoShow();
  DemoShow(const DemoShow&) = delete;
  DemoShow& operator=(const DemoShow&) = delete;

  // Computes the frame for this point in time.
  void update(uint32_t nowMs);

  const Engine& engine() const { return engine_; }
  const AudioFeatures& features() const { return features_; }

 private:
  Patch patch_;
  std::array<Scene, 3> scenes_{};
  Engine engine_;
  SimulatedFeatures music_;
  AudioFeatures features_;
  bool started_ = false;
  uint32_t startMs_ = 0;
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/engine.h"

namespace uniglow {

// Example fixtures, scenes and music for the demo on the console. Every part of
// the light changes at its own time.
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
  // Name of the scene that controls this part of all fixtures.
  const char* sceneName(ScenePart part) const;

 private:
  Show show_;
  LayerTable layers_;
  Engine engine_;
  SimulatedFeatures music_;
  AudioFeatures features_;
  bool started_ = false;
  uint32_t startMs_ = 0;
};

}  // namespace uniglow

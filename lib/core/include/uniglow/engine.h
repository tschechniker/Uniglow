// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#include "uniglow/audio.h"
#include "uniglow/dmx.h"
#include "uniglow/fixtures.h"
#include "uniglow/reactions.h"
#include "uniglow/scenes.h"

namespace uniglow {

// The time source of the main loop. Implemented by each platform. The core
// never reads it, but receives the time as a parameter.
class Clock {
 public:
  virtual ~Clock() = default;

  // Milliseconds since an arbitrary start. Wraps around after 49.7 days.
  virtual uint32_t nowMs() const = 0;
};

struct EngineConfig {
  TempoSpeedConfig tempoSpeed{};
  BeatSceneConfig beatScene{};
  uint32_t fadeMs = 2000;
  float maxFlashHz = 3.0F;
};

// Connects everything: features -> reaction rules -> scenes -> channels.
class Engine {
 public:
  static constexpr float kMaxBaseSpeed = 4.0F;

  // The patch and the scenes are referenced and must outlive the engine. It
  // stays dark until a scene is selected.
  Engine(const Patch& patch, const Scene* scenes, size_t sceneCount,
         const EngineConfig& config = {});

  // Fades to a scene. Returns false and changes nothing if it is unknown or
  // invalid. Selecting the active scene again also changes nothing.
  bool selectScene(size_t index);

  // Speed of all effects without music, 0..kMaxBaseSpeed. 0 stops them.
  void setBaseSpeed(float speed);

  // Computes the next frame. Does not allocate memory.
  void update(uint32_t nowMs, const AudioFeatures& features);

  const Universe& universe() const { return universe_; }
  // The active scene, or nullptr.
  const Scene* scene() const { return active_ ? &scenes_[sceneIndex_] : nullptr; }
  bool isFading() const { return mixer_.isFading(); }
  float speed() const { return baseSpeed_ * tempoRule_.factor(); }

 private:
  void selectNextScene();

  const Patch& patch_;
  const Scene* scenes_;
  size_t sceneCount_;
  EngineConfig config_;
  TempoSpeedRule tempoRule_;
  BeatSceneRule beatRule_;
  SceneMixer mixer_;
  Universe universe_;
  float baseSpeed_ = 1.0F;
  size_t sceneIndex_ = 0;
  bool active_ = false;
  bool started_ = false;
  uint32_t lastMs_ = 0;
};

}  // namespace uniglow

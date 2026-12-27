// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#include "uniglow/audio.h"
#include "uniglow/beat.h"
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
  float maxFlashHz = 3.0F;
};

// Connects everything: features -> reaction rules -> scenes -> channels.
class Engine {
 public:
  static constexpr float kMaxBaseSpeed = 4.0F;
  static constexpr size_t kNoScene = static_cast<size_t>(-1);

  // The patch and the scenes are referenced and must outlive the engine. It
  // stays dark until a scene is selected.
  Engine(const Patch& patch, const Scene* scenes, size_t sceneCount,
         const EngineConfig& config = {});

  // Replaces the list of scenes. activeScene is the new index of the scene that
  // is active now, or kNoScene if it was removed. Then the light fades out,
  // unless another scene is selected.
  void setScenes(const Scene* scenes, size_t sceneCount, size_t activeScene);

  // Shows changes of the active scene.
  void refreshScene();

  void setConfig(const EngineConfig& config);

  // Fades to a scene. Returns false and changes nothing if it is unknown or
  // invalid. Selecting the active scene again also changes nothing.
  bool selectScene(size_t index);

  // Speed of all effects without music, 0..kMaxBaseSpeed. 0 stops them. Effects
  // that are set to beats ignore it while the music has a clear tempo.
  void setBaseSpeed(float speed);

  // Scales the brightness of all fixtures, 0..1.
  void setMaster(float master);

  // Turns all light off at once. Movement and effects continue.
  void setBlackout(bool blackout) { blackout_ = blackout; }

  // Computes the next frame. Does not allocate memory. The patch is always
  // read. The scenes are only read if scenesAvailable is true. Otherwise a due
  // scene change waits until they are.
  void update(uint32_t nowMs, const AudioFeatures& features, bool scenesAvailable = true);

  const Universe& universe() const { return universe_; }
  // The active scene, or nullptr.
  const Scene* scene() const { return active_ ? &scenes_[sceneIndex_] : nullptr; }
  size_t sceneIndex() const { return active_ ? sceneIndex_ : kNoScene; }
  bool isFading() const { return mixer_.isFading(); }
  // What the fixtures show, including master and blackout.
  const FixtureStates& states() const { return output_; }
  float speed() const { return baseSpeed_ * tempoRule_.factor(); }

 private:
  void selectNextScene();
  uint32_t fadeMs(const Scene& scene) const;

  const Patch& patch_;
  const Scene* scenes_;
  size_t sceneCount_;
  EngineConfig config_;
  BeatClock beatClock_;
  TempoSpeedRule tempoRule_;
  BeatSceneRule beatRule_;
  SceneMixer mixer_;
  FixtureStates output_{};
  Universe universe_;
  float master_ = 1.0F;
  bool blackout_ = false;
  bool changePending_ = false;
  float baseSpeed_ = 1.0F;
  size_t sceneIndex_ = 0;
  bool active_ = false;
  bool started_ = false;
  uint32_t lastMs_ = 0;
};

}  // namespace uniglow

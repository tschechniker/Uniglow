// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/engine.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

namespace {

void turnOff(FixtureState& state) {
  state.set(Capability::Dimmer, 0).set(Capability::Shutter, 0);
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (isEmitter(capability)) state.set(capability, 0);
  }
}

}  // namespace

Engine::Engine(const Patch& patch, const Scene* scenes, size_t sceneCount,
               const EngineConfig& config)
    : patch_(patch),
      scenes_(scenes),
      sceneCount_(sceneCount),
      config_(config),
      tempoRule_(config.tempoSpeed),
      beatRule_(config.beatScene) {}

// Fades that are counted in beats end on a beat, even if they start between two.
uint32_t Engine::fadeMs(const Scene& scene) const {
  if (scene.fadeBeats == 0) return scene.fadeMs;
  const BeatTime& time = beatClock_.time();
  float bpm = config_.tempoSpeed.referenceBpm;
  float beats = static_cast<float>(scene.fadeBeats);
  if (beatClock_.followsMusic()) {
    const float phase = static_cast<float>(time.position % BeatTime::kBeat) /
                        static_cast<float>(BeatTime::kBeat);
    bpm = time.bpm;
    beats += std::round(phase) - phase;
  }
  constexpr float kLongestMs = 600000.0F;
  const float ms = beats * 60000.0F / bpm;
  return ms > 0.0F && ms < kLongestMs ? static_cast<uint32_t>(ms) : scene.fadeMs;
}

bool Engine::selectScene(size_t index) {
  if (index >= sceneCount_ || !scenes_[index].isValid(patch_.size())) return false;
  if (active_ && index == sceneIndex_) return true;
  mixer_.start(scenes_[index], fadeMs(scenes_[index]), beatClock_.time());
  beatRule_.restart();
  sceneIndex_ = index;
  active_ = true;
  changePending_ = false;
  return true;
}

void Engine::setScenes(const Scene* scenes, size_t sceneCount, size_t activeScene) {
  static const Scene kDark;
  scenes_ = scenes;
  sceneCount_ = sceneCount;
  changePending_ = false;
  if (!active_) return;
  active_ = activeScene < sceneCount;
  sceneIndex_ = active_ ? activeScene : 0;
  if (!active_) mixer_.start(kDark);
}

void Engine::refreshScene() {
  if (active_ && scenes_[sceneIndex_].isValid(patch_.size())) {
    mixer_.replace(scenes_[sceneIndex_], beatClock_.time());
  }
}

void Engine::setConfig(const EngineConfig& config) {
  config_ = config;
  tempoRule_.setConfig(config.tempoSpeed);
  beatRule_.setConfig(config.beatScene);
}

void Engine::selectNextScene() {
  for (size_t step = 1; step < sceneCount_; ++step) {
    if (selectScene((sceneIndex_ + step) % sceneCount_)) return;
  }
}

void Engine::setBaseSpeed(float speed) {
  if (std::isfinite(speed)) baseSpeed_ = std::clamp(speed, 0.0F, kMaxBaseSpeed);
}

void Engine::setMaster(float master) {
  if (std::isfinite(master)) master_ = std::clamp(master, 0.0F, 1.0F);
}

void Engine::update(uint32_t nowMs, const AudioFeatures& features, bool scenesAvailable) {
  const uint32_t elapsedMs = started_ ? nowMs - lastMs_ : 0;  // correct across the overflow
  started_ = true;
  lastMs_ = nowMs;

  const Scene& active = mixer_.scene();
  tempoRule_.update(features, elapsedMs, active_ && active.followsTempo);
  beatClock_.update(features, elapsedMs, config_.tempoSpeed.minConfidence,
                    config_.tempoSpeed.referenceBpm * baseSpeed_);
  mixer_.advance(elapsedMs, speed(), config_.maxFlashHz, beatClock_.time());

  // A fade always finishes before the music starts the next one.
  const bool mayChange = active_ && active.changesOnBeats && !mixer_.isFading();
  if (beatRule_.update(features, elapsedMs, mayChange)) changePending_ = true;
  if (changePending_ && scenesAvailable) {
    changePending_ = false;
    selectNextScene();
  }

  const bool dark = blackout_ || master_ <= 0.0F;
  output_ = mixer_.states();
  universe_.clear();  // fixtures may have moved to other addresses
  for (size_t i = 0; i < patch_.size(); ++i) {
    FixtureState& state = output_[i];
    if (dark) {
      turnOff(state);
    } else {
      const float dimmer = static_cast<float>(state.get(Capability::Dimmer)) * master_;
      state.set(Capability::Dimmer, static_cast<uint16_t>(std::lround(dimmer)));
    }
    patch_.write(i, state, universe_);
  }
}

}  // namespace uniglow

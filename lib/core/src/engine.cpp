// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/engine.h"

#include <algorithm>
#include <cmath>

namespace uniglow {

Engine::Engine(const Patch& patch, const Scene* scenes, size_t sceneCount,
               const EngineConfig& config)
    : patch_(patch),
      scenes_(scenes),
      sceneCount_(sceneCount),
      config_(config),
      tempoRule_(config.tempoSpeed),
      beatRule_(config.beatScene) {}

bool Engine::selectScene(size_t index) {
  if (index >= sceneCount_ || !scenes_[index].isValid(patch_.size())) return false;
  if (active_ && index == sceneIndex_) return true;
  mixer_.start(scenes_[index], config_.fadeMs);
  beatRule_.restart();
  sceneIndex_ = index;
  active_ = true;
  return true;
}

void Engine::selectNextScene() {
  for (size_t step = 1; step < sceneCount_; ++step) {
    if (selectScene((sceneIndex_ + step) % sceneCount_)) return;
  }
}

void Engine::setBaseSpeed(float speed) {
  if (std::isfinite(speed)) baseSpeed_ = std::clamp(speed, 0.0F, kMaxBaseSpeed);
}

void Engine::update(uint32_t nowMs, const AudioFeatures& features) {
  const uint32_t elapsedMs = started_ ? nowMs - lastMs_ : 0;  // correct across the overflow
  started_ = true;
  lastMs_ = nowMs;

  const Scene* active = scene();
  tempoRule_.update(features, elapsedMs, active && active->followsTempo);
  mixer_.advance(elapsedMs, speed(), config_.maxFlashHz);

  // A fade always finishes before the music starts the next one.
  const bool mayChange = active && active->changesOnBeats && !mixer_.isFading();
  if (beatRule_.update(features, elapsedMs, mayChange)) selectNextScene();

  const FixtureStates& states = mixer_.states();
  for (size_t i = 0; i < patch_.size(); ++i) patch_.write(i, states[i], universe_);
}

}  // namespace uniglow

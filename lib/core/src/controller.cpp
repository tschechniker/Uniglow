// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/controller.h"

namespace uniglow {

namespace {

bool isWithin(float value, float low, float high) { return value >= low && value <= high; }

Show& filled(Show& show) {
  fillSampleShow(show);
  return show;
}

}  // namespace

Controller::Controller()
    : patch_(filled(show_).patch),
      engine_(patch_, show_.scenes.data(), show_.sceneCount, show_.config) {
  change({0, {}, {}, {}});
}

const Universe& Controller::renderFrame(uint32_t nowMs) {
  const std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
  const bool available = lock.owns_lock();
  if (available) takeChanges();
  engine_.update(nowMs, music_.update(nowMs), available);
  ++frame_;
  if (available) publish();
  return engine_.universe();
}

void Controller::takeChanges() {
  engine_.setMaster(live_.master);
  engine_.setBaseSpeed(live_.speed);
  engine_.setBlackout(live_.blackout);
  if (sceneRequested_) engine_.selectScene(live_.scene);
  sceneRequested_ = false;
}

void Controller::publish() {
  if (live_.scene != engine_.sceneIndex()) {  // changed by the music
    live_.scene = engine_.sceneIndex();
    ++live_.revision;
  }
  snapshot_.frame = frame_;
  snapshot_.speed = engine_.speed();
  snapshot_.fading = engine_.isFading();
  snapshot_.fixtureCount = patch_.size();
  snapshot_.states = engine_.states();
}

bool Controller::change(const LiveChange& change) {
  // Written so that NaN is rejected as well.
  if (change.scene && !(*change.scene < show_.sceneCount)) return false;
  if (change.scene && !show_.scenes[*change.scene].isValid(show_.patch.size())) return false;
  if (change.master && !isWithin(*change.master, 0.0F, 1.0F)) return false;
  if (change.speed && !isWithin(*change.speed, 0.0F, Engine::kMaxBaseSpeed)) return false;

  const std::lock_guard<std::mutex> lock(mutex_);
  if (change.scene) {
    live_.scene = *change.scene;
    sceneRequested_ = true;
  }
  live_.master = change.master.value_or(live_.master);
  live_.speed = change.speed.value_or(live_.speed);
  live_.blackout = change.blackout.value_or(live_.blackout);
  ++live_.revision;
  return true;
}

LiveState Controller::live() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return live_;
}

void Controller::copyFrame(FrameSnapshot& frame) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  frame = snapshot_;
}

}  // namespace uniglow

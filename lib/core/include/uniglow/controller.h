// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>

#include "uniglow/audio.h"
#include "uniglow/engine.h"
#include "uniglow/show.h"

namespace uniglow {

// What a user operates during a show.
struct LiveState {
  uint32_t revision = 1;  // grows with every change
  size_t scene = Engine::kNoScene;
  float master = 1.0F;
  float speed = 1.0F;
  bool blackout = false;
};

struct LiveChange {
  std::optional<size_t> scene;
  std::optional<float> master;
  std::optional<float> speed;
  std::optional<bool> blackout;
};

// The result of the latest frame, for display.
struct FrameSnapshot {
  uint32_t frame = 0;
  float speed = 0.0F;  // including the influence of the music
  bool fading = false;
  size_t fixtureCount = 0;
  FixtureStates states{};
};

// Connects the two threads of Uniglow. The render thread computes frames and
// never waits: if the other thread holds the lock, it continues with what it
// has and picks up changes in a later frame. The API thread is the only one
// that changes the show. It holds the lock just to copy memory.
//
// The object takes more than 100 KB and does not belong on a stack.
class Controller {
 public:
  Controller();
  Controller(const Controller&) = delete;
  Controller& operator=(const Controller&) = delete;

  // Render thread. Computes the frame for this point in time. The result is
  // valid until the next call.
  const Universe& renderFrame(uint32_t nowMs);

  // API thread. Applies everything or, if a value is invalid, nothing.
  bool change(const LiveChange& change);
  LiveState live() const;
  void copyFrame(FrameSnapshot& frame) const;
  const Show& show() const { return show_; }

 private:
  void takeChanges();
  void publish();

  // Written by the API thread, with the lock.
  Show show_;

  // Shared, only with the lock.
  mutable std::mutex mutex_;
  LiveState live_;
  bool sceneRequested_ = false;
  FrameSnapshot snapshot_;

  // Render thread only.
  Patch patch_;
  Engine engine_;
  SimulatedFeatures music_;
  uint32_t frame_ = 0;
};

}  // namespace uniglow

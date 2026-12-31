// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/render_thread.h"

#include <chrono>
#include <utility>

#include "platform/linux/steady_clock.h"

namespace uniglow {

RenderThread::RenderThread(PacedDmxOutput& output, Render render)
    : output_(output), render_(std::move(render)), thread_([this] { run(); }) {}

RenderThread::~RenderThread() {
  stop_ = true;
  thread_.join();
}

void RenderThread::run() {
  constexpr std::chrono::milliseconds kFrameTime(25);
  const SteadyClock clock;
  auto nextFrame = std::chrono::steady_clock::now();
  while (!stop_) {
    output_.send(render_(clock.nowMs()));
    nextFrame += kFrameTime;
    // After a long pause, for example standby, do not catch up on old frames.
    const auto now = std::chrono::steady_clock::now();
    if (nextFrame < now) nextFrame = now;
    if (output_.waitForRequest(nextFrame)) nextFrame = std::chrono::steady_clock::now();
  }
}

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/render_thread.h"

#include <chrono>

#include "platform/linux/steady_clock.h"

namespace uniglow {

RenderThread::RenderThread(Controller& controller, DmxOutput& output)
    : controller_(controller), output_(output), thread_([this] { run(); }) {}

RenderThread::~RenderThread() {
  stop_ = true;
  thread_.join();
}

void RenderThread::run() {
  constexpr std::chrono::milliseconds kFrameTime(25);
  const SteadyClock clock;
  auto nextFrame = std::chrono::steady_clock::now();
  while (!stop_) {
    controller_.setDmxState(output_.state());
    output_.send(controller_.renderFrame(clock.nowMs()));
    nextFrame += kFrameTime;
    // After a long pause, for example standby, do not catch up on old frames.
    const auto now = std::chrono::steady_clock::now();
    if (nextFrame < now) nextFrame = now;
    std::this_thread::sleep_until(nextFrame);
  }
}

}  // namespace uniglow

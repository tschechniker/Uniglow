// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <thread>

#include "uniglow/controller.h"
#include "uniglow/dmx.h"

namespace uniglow {

// Computes and sends 40 frames per second until it is destroyed.
class RenderThread {
 public:
  RenderThread(Controller& controller, DmxOutput& output);
  ~RenderThread();
  RenderThread(const RenderThread&) = delete;
  RenderThread& operator=(const RenderThread&) = delete;

 private:
  void run();

  Controller& controller_;
  DmxOutput& output_;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <thread>

#include "platform/linux/paced_dmx_output.h"
#include "uniglow/dmx.h"

namespace uniglow {

// Computes and sends frames until it is destroyed: when the output asks for one,
// otherwise 40 per second.
class RenderThread {
 public:
  using Render = std::function<const Universe&(uint32_t nowMs)>;

  RenderThread(PacedDmxOutput& output, Render render);
  ~RenderThread();
  RenderThread(const RenderThread&) = delete;
  RenderThread& operator=(const RenderThread&) = delete;

 private:
  void run();

  PacedDmxOutput& output_;
  const Render render_;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

}  // namespace uniglow

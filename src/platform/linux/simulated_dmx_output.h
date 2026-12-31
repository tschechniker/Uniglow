// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

#include "platform/linux/paced_dmx_output.h"
#include "uniglow/dmx.h"

namespace uniglow {

// Prints channel values instead of sending them.
class SimulatedDmxOutput : public PacedDmxOutput {
 public:
  // Prints the first channelCount channels of every nth frame, or nothing
  // without a file.
  SimulatedDmxOutput(std::FILE* file, size_t channelCount, uint32_t everyNthFrame);

  bool send(const Universe& universe) override;
  DmxState state() const override { return DmxState::Simulated; }

  uint32_t frameCount() const { return frameCount_; }

 private:
  std::FILE* file_;
  size_t channelCount_;
  uint32_t everyNthFrame_;
  uint32_t frameCount_ = 0;
};

}  // namespace uniglow

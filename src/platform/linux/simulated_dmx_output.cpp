// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/simulated_dmx_output.h"

#include <algorithm>

namespace uniglow {

SimulatedDmxOutput::SimulatedDmxOutput(std::FILE* file, size_t channelCount,
                                       uint32_t everyNthFrame)
    : file_(file),
      channelCount_(std::min(channelCount, Universe::size())),
      everyNthFrame_(std::max<uint32_t>(everyNthFrame, 1)) {}

bool SimulatedDmxOutput::send(const Universe& universe) {
  if (frameCount_++ % everyNthFrame_ != 0 || !file_) return true;
  std::fputs("  DMX", file_);
  for (size_t i = 0; i < channelCount_; ++i) std::fprintf(file_, " %3u", universe.get(i));
  std::fputc('\n', file_);
  return std::ferror(file_) == 0;
}

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/console_demo.h"

#include <chrono>
#include <cstdio>
#include <thread>

#include "demo_show.h"
#include "platform/linux/simulated_dmx_output.h"
#include "platform/linux/steady_clock.h"
#include "uniglow/version.h"

namespace {

using uniglow::DemoShow;

constexpr uint32_t kPrintEveryNthFrame = 20;  // twice per second

void printStatus(uint32_t showMs, const DemoShow& show) {
  const uniglow::Engine& engine = show.engine();
  const uniglow::AudioFeatures& features = show.features();
  std::printf("%6.1f s  %-6s %-7s %-6s %-6s  ", showMs / 1000.0,
              show.sceneName(uniglow::ScenePart::Color),
              show.sceneName(uniglow::ScenePart::Brightness),
              show.sceneName(uniglow::ScenePart::Movement), engine.isFading() ? "(fade)" : "");
  if (features.silence) {
    std::printf("silence           ");
  } else {
    std::printf("%3.0f BPM  beat %3u ", static_cast<double>(features.bpm),
                static_cast<unsigned>(features.beatCount));
  }
  std::printf(" speed %.2fx\n", static_cast<double>(engine.speed()));
}

}  // namespace

namespace uniglow {

int runConsoleDemo(uint32_t seconds, bool fast) {
  std::printf("Uniglow %s demo with simulated music and DMX output\n", uniglow::version());
  std::printf("Channels 1-20: two moving heads, 21-34: two RGBWA+UV PARs\n\n");

  static DemoShow show;
  uniglow::SimulatedDmxOutput output(stdout, DemoShow::kUsedChannels, kPrintEveryNthFrame);
  const SteadyClock clock;
  const uint32_t startMs = clock.nowMs();
  auto nextFrame = std::chrono::steady_clock::now();

  const uint32_t frames = seconds * 1000 / DemoShow::kFrameMs;
  for (uint32_t frame = 0; frame <= frames; ++frame) {
    const uint32_t showMs = fast ? frame * DemoShow::kFrameMs : clock.nowMs() - startMs;
    show.update(showMs);
    if (frame % kPrintEveryNthFrame == 0) printStatus(showMs, show);
    if (!output.send(show.engine().universe())) return 1;
    if (!fast) {
      std::fflush(stdout);
      nextFrame += std::chrono::milliseconds(DemoShow::kFrameMs);
      std::this_thread::sleep_until(nextFrame);
    }
  }
  std::printf("\n%u frames computed\n", static_cast<unsigned>(output.frameCount()));
  return 0;
}

}  // namespace uniglow

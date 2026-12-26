// SPDX-License-Identifier: GPL-3.0-or-later
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "demo_show.h"
#include "platform/linux/simulated_dmx_output.h"
#include "uniglow/version.h"

namespace {

using uniglow::DemoShow;

constexpr uint32_t kPrintEveryNthFrame = 20;  // twice per second
constexpr unsigned long kMaxSeconds = 24UL * 60 * 60;

class SteadyClock : public uniglow::Clock {
 public:
  uint32_t nowMs() const override {
    using namespace std::chrono;
    return static_cast<uint32_t>(
        duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
  }
};

void printUsage(std::FILE* file) {
  std::fputs(
      "Usage: uniglow [--seconds N] [--fast]\n"
      "\n"
      "Runs a light show with simulated music and prints the DMX channels.\n"
      "\n"
      "  --seconds N  length of the show, 1 to 86400 (default: 40)\n"
      "  --fast       do not wait between frames\n"
      "  --help       show this help\n",
      file);
}

bool parseSeconds(const char* text, uint32_t& seconds) {
  if (text[0] < '0' || text[0] > '9') return false;
  char* end = nullptr;
  errno = 0;
  const unsigned long value = std::strtoul(text, &end, 10);
  if (errno != 0 || *end != '\0' || value < 1 || value > kMaxSeconds) return false;
  seconds = static_cast<uint32_t>(value);
  return true;
}

void printStatus(uint32_t showMs, const DemoShow& show) {
  const uniglow::Engine& engine = show.engine();
  const uniglow::AudioFeatures& features = show.features();
  std::printf("%6.1f s  %-10s %-7s  ", showMs / 1000.0, engine.scene()->name.c_str(),
              engine.isFading() ? "(fade)" : "");
  if (features.silence) {
    std::printf("silence           ");
  } else {
    std::printf("%3.0f BPM  beat %3u ", static_cast<double>(features.bpm),
                static_cast<unsigned>(features.beatCount));
  }
  std::printf(" speed %.2fx\n", static_cast<double>(engine.speed()));
}

}  // namespace

int main(int argc, char** argv) {
  uint32_t seconds = 40;
  bool fast = false;
  for (int i = 1; i < argc; ++i) {
    if (std::strcmp(argv[i], "--help") == 0) {
      printUsage(stdout);
      return 0;
    }
    if (std::strcmp(argv[i], "--fast") == 0) {
      fast = true;
    } else if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc &&
               parseSeconds(argv[i + 1], seconds)) {
      ++i;
    } else {
      printUsage(stderr);
      return 2;
    }
  }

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

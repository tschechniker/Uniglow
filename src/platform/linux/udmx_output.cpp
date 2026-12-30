// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/udmx_output.h"

#include <algorithm>
#include <cstdio>

namespace uniglow {

using udmx::Problem;

namespace {

constexpr int kMaxErrors = 3;  // in a row, then connect again
constexpr size_t kChannelBlock = 32;

// In whole blocks, so that there are only a few different lengths.
size_t channelsFor(const Universe& universe) {
  const size_t blocks = (universe.usedSize() + kChannelBlock - 1) / kChannelBlock;
  return std::max<size_t>(blocks, 1) * kChannelBlock;
}

static_assert(kUniverseSize % kChannelBlock == 0);

const char* textOf(Problem problem) {
  switch (problem) {
    case Problem::None:
      return "sending to the uDMX adapter";
    case Problem::Gone:
      return "the uDMX adapter is not connected, waiting for it";
    case Problem::Denied:
      return "no permission to use the uDMX adapter, please install 60-uniglow-udmx.rules as "
             "described in the README";
    case Problem::Busy:
      return "another program uses the uDMX adapter";
    case Problem::Failed:
      break;
  }
  return "the uDMX adapter does not work, trying again";
}

}  // namespace

UdmxOutput::UdmxOutput(Kernel& kernel, udmx::UsbPaths paths, bool isRequired, Timing timing)
    : paths_(std::move(paths)),
      timing_(timing),
      state_(isRequired ? DmxState::Failed : DmxState::Simulated),
      adapter_(kernel),
      thread_([this] { run(); }) {}

UdmxOutput::~UdmxOutput() {
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  wake_.notify_all();
  thread_.join();
}

bool UdmxOutput::send(const Universe& universe) {
  const std::lock_guard<std::mutex> lock(mutex_);
  latest_ = universe;
  return state_ != DmxState::Failed;
}

void UdmxOutput::run() {
  while (true) {
    {
      const std::lock_guard<std::mutex> lock(mutex_);
      if (stop_) break;
    }
    if (adapter_.isOpen() || connect()) {
      transmit();
    } else {
      sleep(timing_.search);
    }
  }
  darken();
}

bool UdmxOutput::connect() {
  const std::string path = udmx::findAdapter(paths_);
  const Problem problem = path.empty() ? Problem::Gone : adapter_.open(path);
  if (problem == Problem::None) {
    errors_ = 0;
    sentChannels_ = 0;
    return true;
  }
  // An adapter that is not there is only a fault if it is expected.
  if (problem != Problem::Gone || state_ != DmxState::Simulated) disconnect(problem);
  return false;
}

void UdmxOutput::transmit() {
  const auto start = std::chrono::steady_clock::now();
  Universe next;
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    next = latest_;
  }
  // Fixtures may have left channels behind that would keep their last values.
  const size_t channels = channelsFor(next);
  const Problem problem =
      adapter_.send(next, channels == sentChannels_ ? channels : kUniverseSize);
  if (problem == Problem::None) {
    errors_ = 0;
    sentChannels_ = channels;
    state_ = DmxState::Active;
    report(Problem::None);
    const auto used = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start);
    sleep(timing_.period - used);
    return;
  }
  sentChannels_ = 0;  // nobody knows how many have arrived
  if (problem != Problem::Failed || ++errors_ >= kMaxErrors) {
    disconnect(problem);
    sleep(timing_.search);
  } else {
    sleep(timing_.retry);
  }
}

// The adapter keeps the last values, so nobody could turn off the light.
void UdmxOutput::darken() {
  for (int i = 0; i < kMaxErrors && adapter_.isOpen(); ++i) {
    const Problem problem = adapter_.send(Universe());
    if (problem == Problem::None || problem == Problem::Gone) return;
    std::this_thread::sleep_for(timing_.retry);
  }
}

void UdmxOutput::disconnect(Problem problem) {
  adapter_.close();
  state_ = DmxState::Failed;
  report(problem);
}

// Only says what is new.
void UdmxOutput::report(Problem problem) {
  if (reported_ == problem) return;
  reported_ = problem;
  std::fprintf(stderr, "uniglow: %s\n", textOf(problem));
}

void UdmxOutput::sleep(std::chrono::milliseconds time) {
  std::unique_lock<std::mutex> lock(mutex_);
  wake_.wait_for(lock, time, [this] { return stop_; });
}

}  // namespace uniglow

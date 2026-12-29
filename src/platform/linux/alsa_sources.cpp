// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/alsa_sources.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <utility>

#include "platform/linux/steady_clock.h"

namespace uniglow {

namespace {

constexpr int kCheckMs = 250;  // whether it is still allowed to run
constexpr uint32_t kSearchMs = 2000;
constexpr uint32_t kRetryMs = 2000;
constexpr uint32_t kNoSamplesMs = 2000;

// Correct across the overflow of the clock.
bool isDue(uint32_t now, uint32_t time) { return static_cast<int32_t>(now - time) >= 0; }

}  // namespace

AlsaSources::AlsaSources(alsa::Kernel& kernel, std::string directory,
                         std::function<bool()> isAllowed)
    : kernel_(kernel),
      directory_(std::move(directory)),
      isAllowed_(std::move(isAllowed)),
      wake_(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)),
      recorder_(kernel),
      thread_([this] { run(); }) {}

AlsaSources::~AlsaSources() {
  stop_ = true;
  ::eventfd_write(wake_, 1);
  thread_.join();
  if (wake_ >= 0) ::close(wake_);
}

bool AlsaSources::get(size_t index, AudioSource& source) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (index >= inputs_.size()) return false;
  source = inputs_[index].source;
  return true;
}

void AlsaSources::select(std::string_view id) {
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    selected_ = id;
    ++selection_;
    state_ = AudioState::Connecting;
    latch_.write({});
  }
  ::eventfd_write(wake_, 1);
}

// --- Audio thread ---

void AlsaSources::run() {
  while (!stop_) {
    const uint32_t now = SteadyClock().nowMs();
    if (isAllowed_()) {
      if (!hasSearched_ || isDue(now, searchAt_)) findDevices(now);
      follow(now);
      if (recorder_.isOpen()) listen(now);
    } else {
      stop();
      setInputs({});
      hasSearched_ = isRetrying_ = false;
      setState(AudioState::Connecting);
    }
    wait();
  }
}

// Also ends when somebody chooses a source or stops the program.
void AlsaSources::wait() {
  pollfd polled[2] = {{wake_, POLLIN, 0}, {recorder_.file(), POLLIN, 0}};
  ::poll(polled, 2, kCheckMs);
  eventfd_t ignored = 0;
  if (polled[0].revents & POLLIN) ::eventfd_read(wake_, &ignored);

  const std::lock_guard<std::mutex> lock(mutex_);
  if (followed_ == selection_) return;
  followed_ = selection_;
  wanted_ = selected_;
  isRetrying_ = false;
}

void AlsaSources::findDevices(uint32_t now) {
  alsa::InputList list = alsa::findInputs(kernel_, directory_);
  isDenied_ = list.isDenied;
  setInputs(std::move(list.inputs));
  hasSearched_ = true;
  searchAt_ = now + kSearchMs;
}

// Brings the recording in line with the choice.
void AlsaSources::follow(uint32_t now) {
  if (recorder_.isOpen() && opened_ != wanted_) stop();
  if (isRetrying_ && isDue(now, retryAt_)) isRetrying_ = false;
  if (recorder_.isOpen() || isRetrying_ || wanted_.empty()) return;

  // Only this thread changes the list, so it can read it without the lock.
  const auto input = std::find_if(inputs_.begin(), inputs_.end(), [this](const alsa::Input& one) {
    return one.source.id.view() == wanted_;
  });
  if (input == inputs_.end()) {
    setState(isDenied_ ? AudioState::Failed : AudioState::Missing);
    return;
  }
  const alsa::Problem problem = recorder_.open(input->path);
  if (problem != alsa::Problem::None) {
    retryLater(problem, now);
    return;
  }
  opened_ = wanted_;
  mixer_ = std::make_unique<alsa::Mixer>(recorder_.format());
  analysis_ = std::make_unique<AudioAnalysis>(mixer_->rate());
  bytes_.resize(kReadFrames * recorder_.format().frameBytes());
  samplesAt_ = now;
  setState(AudioState::Running);
}

void AlsaSources::listen(uint32_t now) {
  constexpr int kMostReads = 64;  // returns to the other work even if it is too slow
  for (int i = 0; i < kMostReads; ++i) {
    size_t frames = 0;
    const alsa::Problem problem = recorder_.read(bytes_.data(), kReadFrames, frames);
    if (problem != alsa::Problem::None) {
      retryLater(problem, now);
      return;
    }
    if (frames > 0) {
      samplesAt_ = now;
      write(analysis_->process(samples_.data(),
                               mixer_->mix(bytes_.data(), frames, samples_.data())));
    }
    if (frames < kReadFrames) break;
  }
  if (isDue(now, samplesAt_ + kNoSamplesMs)) retryLater(alsa::Problem::Failed, now);
}

void AlsaSources::stop() {
  if (!recorder_.isOpen()) return;
  recorder_.close();
  mixer_.reset();
  analysis_.reset();
  write({});
}

void AlsaSources::retryLater(alsa::Problem problem, uint32_t now) {
  stop();
  setState(problem == alsa::Problem::Gone ? AudioState::Missing : AudioState::Failed);
  isRetrying_ = true;
  retryAt_ = now + kRetryMs;
}

void AlsaSources::setInputs(std::vector<alsa::Input> inputs) {
  const std::lock_guard<std::mutex> lock(mutex_);
  const bool isSame =
      std::equal(inputs.begin(), inputs.end(), inputs_.begin(), inputs_.end(),
                 [](const alsa::Input& a, const alsa::Input& b) {
                   return a.source.id.view() == b.source.id.view() &&
                          a.source.name.view() == b.source.name.view() && a.path == b.path;
                 });
  if (isSame) return;
  inputs_ = std::move(inputs);
  isAvailable_ = !inputs_.empty();
  ++revision_;
}

void AlsaSources::setState(AudioState state) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (selection_ == followed_) state_ = state;
}

void AlsaSources::write(const AudioFeatures& features) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (selection_ == followed_) latch_.write(features);
}

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "platform/linux/alsa_device.h"
#include "uniglow/audio.h"

namespace uniglow {

// Listens to the inputs of the sound cards directly through the kernel, for
// computers without a sound service. A device can only be used by one program, so
// this lets go of everything as soon as it is not allowed any more. The samples
// only pass through the memory of its thread.
class AlsaSources : public AudioSources {
 public:
  // Asks several times per second in its thread whether it is allowed to run.
  AlsaSources(alsa::Kernel& kernel, std::string directory, std::function<bool()> isAllowed);
  ~AlsaSources() override;
  AlsaSources(const AlsaSources&) = delete;
  AlsaSources& operator=(const AlsaSources&) = delete;

  bool isAvailable() const override { return isAvailable_; }
  bool get(size_t index, AudioSource& source) const override;
  void select(std::string_view id) override;
  AudioState state() const override { return state_; }
  uint32_t revision() const override { return revision_; }
  void read(AudioFeatures& features) const override { latch_.read(features); }

 private:
  static constexpr size_t kReadFrames = 512;

  void run();
  void wait();
  void findDevices(uint32_t now);
  void follow(uint32_t now);
  void listen(uint32_t now);
  void stop();
  void retryLater(alsa::Problem problem, uint32_t now);
  void setInputs(std::vector<alsa::Input> inputs);
  // Ignored if somebody has chosen another source in the meantime.
  void setState(AudioState state);
  void write(const AudioFeatures& features);

  alsa::Kernel& kernel_;
  const std::string directory_;
  const std::function<bool()> isAllowed_;

  // Shared.
  mutable std::mutex mutex_;
  std::vector<alsa::Input> inputs_;
  std::string selected_;
  uint32_t selection_ = 0;  // counts the choices
  std::atomic<bool> isAvailable_{false};
  std::atomic<AudioState> state_{AudioState::Connecting};
  std::atomic<uint32_t> revision_{0};
  std::atomic<bool> stop_{false};
  FeatureLatch latch_;
  int wake_ = -1;

  // Audio thread only.
  std::string wanted_;  // the choice that this thread works on
  uint32_t followed_ = 0;
  std::string opened_;
  alsa::Recorder recorder_;
  std::unique_ptr<alsa::Mixer> mixer_;
  std::unique_ptr<AudioAnalysis> analysis_;
  std::vector<uint8_t> bytes_;
  std::array<int16_t, kReadFrames> samples_{};
  uint32_t samplesAt_ = 0;
  bool hasSearched_ = false;
  uint32_t searchAt_ = 0;
  bool isDenied_ = false;
  bool isRetrying_ = false;
  uint32_t retryAt_ = 0;

  std::thread thread_;  // last, so that it starts with a complete object
};

}  // namespace uniglow

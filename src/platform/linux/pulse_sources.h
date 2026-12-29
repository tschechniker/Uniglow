// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "platform/linux/pulse_protocol.h"
#include "uniglow/audio.h"

namespace uniglow {

// Listens to the inputs and outputs that PulseAudio or PipeWire offer. Reports
// Unavailable while neither of them runs, and finds them when they start. The
// samples only pass through the memory of its thread.
class PulseSources : public AudioSources {
 public:
  PulseSources();
  ~PulseSources() override;
  PulseSources(const PulseSources&) = delete;
  PulseSources& operator=(const PulseSources&) = delete;

  bool isAvailable() const override { return isAvailable_; }
  bool get(size_t index, AudioSource& source) const override;
  void select(std::string_view id) override;
  AudioState state() const override { return state_; }
  uint32_t revision() const override { return revision_; }
  void read(AudioFeatures& features) const override { latch_.read(features); }

  // True if nothing accepts connections, so that no service uses the sound cards.
  // Stays false while a service restarts quickly.
  bool isAbsent() const { return isAbsent_; }

 private:
  static constexpr size_t kBlockSamples = 512;

  void run();
  bool connect();
  void serve();
  void disconnect();
  void wait(int timeoutMs, bool withSocket);
  int nextTimeout(uint32_t now) const;

  bool send(const std::string& packet);
  bool receive();
  bool handleCommand(const uint8_t* data, size_t size);
  bool handleReply(uint32_t tag, pulse::Reader& reader);
  bool handleError(uint32_t tag);
  void handleSamples(const uint8_t* data, size_t size);

  bool requestSources();
  bool follow();
  bool stopStream();
  void retryLater(AudioState state);
  void setSources(bool isAvailable, std::vector<AudioSource> sources);
  // Ignored if somebody has chosen another source in the meantime.
  void setState(AudioState state);
  void beSilent();

  // Shared.
  mutable std::mutex mutex_;
  std::vector<AudioSource> sources_;
  std::string selected_;
  uint32_t selection_ = 0;  // counts the choices
  std::atomic<bool> isAvailable_{false};
  std::atomic<bool> isAbsent_{false};
  std::atomic<AudioState> state_{AudioState::Connecting};
  std::atomic<uint32_t> revision_{0};
  std::atomic<bool> stop_{false};
  FeatureLatch latch_;
  int wake_ = -1;

  // Audio thread only.
  int socket_ = -1;
  std::vector<uint8_t> input_;
  size_t inputSize_ = 0;
  uint32_t nextTag_ = 0;
  uint32_t sourcesTag_ = 0;  // 0: no request is running
  uint32_t recordTag_ = 0;
  bool isListOutdated_ = false;
  uint32_t answerDue_ = 0;
  uint32_t openRequests_ = 0;
  std::string wanted_;  // the choice that this thread works on
  uint32_t followed_ = 0;
  std::string streamSource_;
  uint32_t stream_ = pulse::kNone;
  bool isRetrying_ = false;
  uint32_t retryAt_ = 0;
  uint32_t samplesAt_ = 0;
  bool isSilent_ = true;
  bool hasHalfSample_ = false;
  uint8_t halfSample_ = 0;
  std::array<int16_t, kBlockSamples> block_{};
  size_t blockSize_ = 0;
  AudioAnalysis analysis_{pulse::kSampleRate};

  std::thread thread_;  // last, so that it starts with a complete object
};

}  // namespace uniglow

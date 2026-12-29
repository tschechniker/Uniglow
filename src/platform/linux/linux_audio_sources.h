// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>

#include "platform/linux/alsa_sources.h"
#include "platform/linux/pulse_sources.h"

namespace uniglow {

// Usually /dev/snd. Tests use another one, so that they never listen to the computer.
std::string soundDeviceDirectory();

// Uses the sound service if there is one, because it shares the sound cards with
// other programs. Otherwise listens to the sound cards directly.
class LinuxAudioSources : public AudioSources {
 public:
  LinuxAudioSources(alsa::Kernel& kernel, std::string deviceDirectory);

  bool isAvailable() const override { return active().isAvailable(); }
  bool get(size_t index, AudioSource& source) const override { return active().get(index, source); }
  void select(std::string_view id) override;
  AudioState state() const override;
  uint32_t revision() const override { return service_.revision() + devices_.revision(); }
  void read(AudioFeatures& features) const override { active().read(features); }

 private:
  const AudioSources& active() const {
    if (service_.isAbsent()) return devices_;
    return service_;
  }

  PulseSources service_;
  AlsaSources devices_;
  std::atomic<bool> wantsDevice_{false};
};

}  // namespace uniglow

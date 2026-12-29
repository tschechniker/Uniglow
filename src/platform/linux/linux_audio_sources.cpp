// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/linux_audio_sources.h"

#include <cstdlib>
#include <utility>

namespace uniglow {

std::string soundDeviceDirectory() {
  const char* const directory = std::getenv("UNIGLOW_SOUND_DEVICES");
  return directory && directory[0] != '\0' ? directory : "/dev/snd";
}

LinuxAudioSources::LinuxAudioSources(alsa::Kernel& kernel, std::string deviceDirectory)
    : devices_(kernel, std::move(deviceDirectory), [this] { return service_.isAbsent(); }) {}

void LinuxAudioSources::select(std::string_view id) {
  wantsDevice_ = id.substr(0, alsa::kIdPrefix.size()) == alsa::kIdPrefix;
  service_.select(id);
  devices_.select(id);
}

AudioState LinuxAudioSources::state() const {
  // A source of the service is not missing just because the service is.
  if (service_.isAbsent() && !wantsDevice_) return service_.state();
  return active().state();
}

}  // namespace uniglow

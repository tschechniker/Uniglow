// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/switches.h"

#include <algorithm>

namespace uniglow {

bool ShowSwitch::add(const SwitchChannel& channel) {
  if (channelCount >= channels.size()) return false;
  for (size_t i = 0; i < channelCount; ++i) {
    if (channels[i].fixtureId == channel.fixtureId && channels[i].offset == channel.offset) {
      return false;
    }
  }
  channels[channelCount++] = channel;
  return true;
}

bool ShowSwitch::uses(uint32_t fixtureId) const {
  return std::any_of(
      channels.begin(), channels.begin() + channelCount,
      [fixtureId](const SwitchChannel& channel) { return channel.fixtureId == fixtureId; });
}

void ShowSwitch::removeFixture(uint32_t fixtureId) {
  const auto begin = channels.begin();
  const auto end = std::remove_if(
      begin, begin + channelCount,
      [fixtureId](const SwitchChannel& channel) { return channel.fixtureId == fixtureId; });
  channelCount = static_cast<uint8_t>(end - begin);
}

bool SwitchSet::has(uint32_t id) const {
  return id != 0 && std::find(ids_.begin(), ids_.end(), id) != ids_.end();
}

void SwitchSet::set(uint32_t id, bool on) {
  if (id == 0 || has(id) == on) return;
  if (on) {
    const auto place = std::find(ids_.begin(), ids_.end(), uint32_t{0});
    if (place != ids_.end()) *place = id;
  } else {
    std::fill(std::remove(ids_.begin(), ids_.end(), id), ids_.end(), 0);
  }
}

}  // namespace uniglow

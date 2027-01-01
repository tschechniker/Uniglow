// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/fixtures.h"

#include <algorithm>

namespace uniglow {

namespace {

uint16_t scale(uint16_t value, uint16_t factor) {
  return static_cast<uint16_t>((uint32_t{value} * factor + kFullValue / 2) / kFullValue);
}

}  // namespace

uint8_t DimmerRange::toDmx(uint16_t level) const {
  const int step = level >> 8;
  if (step == 0) return off;
  const int distance = high - low;
  const int rounding = distance < 0 ? -127 : 127;
  return static_cast<uint8_t>(low + (distance * step + rounding) / 255);
}

uint16_t BeamRange::toFineDmx(uint16_t value) const {
  constexpr int32_t kStep = 257;  // from 8 to 16 bits, so that 255 becomes 65535
  const int64_t distance = (int32_t{high} - low) * kStep;
  return static_cast<uint16_t>(low * kStep + distance * value / kFullValue);
}

uint8_t BeamRange::toDmx(uint16_t value) const {
  return static_cast<uint8_t>((uint32_t{toFineDmx(value)} + 128) / 257);
}

CapabilitySet FixtureProfile::capabilities(size_t section) const {
  CapabilitySet result;
  CapabilitySet shared;
  bool hasLight = false;
  for (size_t i = 0; i < mappingCount && i < mappings.size(); ++i) {
    const Capability capability = mappings[i].capability;
    if (mappings[i].section == ChannelMapping::kShared) {
      shared.add(capability);
    } else if (mappings[i].section == section) {
      result.add(capability);
      hasLight = hasLight || isEmitter(capability) || capability == Capability::Dimmer ||
                 capability == Capability::ColorWheel || capability == Capability::Gobo;
    }
  }
  // A section that only moves is not lit by the shared dimmer.
  for (const Capability capability : {Capability::Dimmer, Capability::Shutter}) {
    if (hasLight && shared.has(capability)) result.add(capability);
  }
  return result;
}

bool FixtureProfile::hasFilters(size_t section) const {
  return std::any_of(mappings.begin(), mappings.begin() + mappingCount,
                     [section](const ChannelMapping& mapping) {
                       return mapping.isFilter && mapping.section == section;
                     });
}

FixtureState FixtureProfile::restState() const {
  FixtureState state;
  for (size_t i = 0; i < kCapabilityCount; ++i) {
    const auto capability = static_cast<Capability>(i);
    if (hasOwnRest(capability)) state.set(capability, beam[capability].rest);
  }
  return state;
}

const Gobo* FixtureProfile::findGobo(std::string_view name) const {
  const auto end = gobos.begin() + goboCount;
  const auto found = std::find_if(gobos.begin(), end,
                                  [&](const Gobo& gobo) { return gobo.name.view() == name; });
  return found == end ? nullptr : &*found;
}

bool FixtureProfile::isValid() const {
  if (footprint < 1 || footprint > kUniverseSize) return false;
  if (mappingCount > mappings.size()) return false;
  if (sectionCount < 1 || sectionCount > kMaxSections) return false;
  if (!motion.isValid()) return false;

  const auto uses = [](const ChannelMapping& mapping, int32_t offset) {
    return mapping.offset == offset || mapping.fineOffset == offset;
  };
  std::array<bool, kMaxSections> hasChannel{};
  for (size_t i = 0; i < mappingCount; ++i) {
    const ChannelMapping& mapping = mappings[i];
    const bool hasFine = mapping.fineOffset != ChannelMapping::kNoFine;
    if (static_cast<size_t>(mapping.capability) >= kCapabilityCount) return false;
    if (mapping.isFilter && !isRgb(mapping.capability)) return false;
    if (mapping.section == ChannelMapping::kShared) {
      const bool canShare =
          mapping.capability == Capability::Dimmer || mapping.capability == Capability::Shutter;
      if (sectionCount < 2 || !canShare) return false;
    } else {
      if (mapping.section >= sectionCount) return false;
      hasChannel[mapping.section] = true;
    }
    if (mapping.offset >= footprint) return false;
    if (hasFine) {
      if (mapping.fineOffset < 0 || mapping.fineOffset >= footprint) return false;
      if (mapping.fineOffset == mapping.offset) return false;
      if (isDiscrete(mapping.capability)) return false;
      const bool isPrecise =
          mapping.capability == Capability::Zoom || mapping.capability == Capability::Focus;
      if (isBeam(mapping.capability) && !isPrecise) return false;
      if (mapping.capability == Capability::Dimmer && !dimmer.isFull()) return false;
    }
    for (size_t j = 0; j < i; ++j) {
      if (mappings[j].capability == mapping.capability && mappings[j].section == mapping.section) {
        return false;
      }
      // A section has either colored light or filters.
      if (isRgb(mappings[j].capability) && isRgb(mapping.capability) &&
          mappings[j].section == mapping.section && mappings[j].isFilter != mapping.isFilter) {
        return false;
      }
      if (uses(mappings[j], mapping.offset)) return false;
      if (hasFine && uses(mappings[j], mapping.fineOffset)) return false;
    }
  }
  for (size_t i = 0; i < sectionCount; ++i) {
    if (!hasChannel[i] && (sectionCount > 1 || mappingCount > 0)) return false;
  }
  if (goboCount > gobos.size()) return false;
  const auto isGobo = [](const ChannelMapping& mapping) {
    return mapping.capability == Capability::Gobo;
  };
  if (goboCount > 0 && std::none_of(mappings.begin(), mappings.begin() + mappingCount, isGobo)) {
    return false;
  }
  for (size_t i = 0; i < goboCount; ++i) {
    const std::string_view name = gobos[i].name.view();
    if (name.empty() || name.size() > kMaxGoboNameBytes || findGobo(name) != &gobos[i]) return false;
  }
  if (fixedCount > fixedChannels.size()) return false;
  for (size_t i = 0; i < fixedCount; ++i) {
    const uint16_t offset = fixedChannels[i].offset;
    if (offset >= footprint) return false;
    for (size_t j = 0; j < mappingCount; ++j) {
      if (uses(mappings[j], offset)) return false;
    }
    for (size_t j = 0; j < i; ++j) {
      if (fixedChannels[j].offset == offset) return false;
    }
  }
  return true;
}

size_t Patch::freeIndex() const {
  for (size_t i = 0; i < entries_.size(); ++i) {
    if (!entries_[i].used) return i;
  }
  return kNone;
}

PatchResult Patch::check(size_t fixture, const FixtureProfile& profile, DmxAddress address) const {
  if (!profile.isValid()) return PatchResult::InvalidProfile;
  if (fixture >= entries_.size()) return PatchResult::Full;
  if (has(fixture) && !isFixture(fixture)) return PatchResult::Full;  // a section of another one

  size_t available = 0;
  for (size_t i = 0; i < entries_.size(); ++i) {
    if (!entries_[i].used || entries_[i].fixture == fixture) ++available;
  }
  if (profile.sectionCount > available) return PatchResult::Full;

  const size_t start = address.index();
  const size_t end = start + profile.footprint;
  if (end > kUniverseSize) return PatchResult::OutOfRange;

  for (size_t i = 0; i < size_; ++i) {
    if (!isFixture(i) || i == fixture) continue;
    const size_t otherStart = entries_[i].address.index();
    const size_t otherEnd = otherStart + entries_[i].profile.footprint;
    if (start < otherEnd && otherStart < end) return PatchResult::Overlap;
  }
  return PatchResult::Ok;
}

PatchResult Patch::add(const FixtureProfile& profile, DmxAddress address) {
  return set(freeIndex(), profile, address);
}

PatchResult Patch::set(size_t fixture, const FixtureProfile& profile, DmxAddress address) {
  const PatchResult result = check(fixture, profile, address);
  if (result != PatchResult::Ok) return result;
  Entry& entry = entries_[fixture];
  const size_t before = entry.used ? entry.profile.sectionCount : 0;
  for (size_t i = profile.sectionCount; i < before; ++i) release(entry.sections[i]);
  entry.profile = profile;
  entry.address = address;
  for (size_t i = 0; i < profile.sectionCount; ++i) {
    if (i >= before) {
      const size_t index = i == 0 ? fixture : freeIndex();
      entry.sections[i] = static_cast<uint8_t>(index);
      entries_[index].used = true;
      entries_[index].fixture = static_cast<uint8_t>(fixture);
      if (index >= size_) size_ = index + 1;
    }
    entries_[entry.sections[i]].capabilities = profile.capabilities(i);
    entries_[entry.sections[i]].hasFilters = profile.hasFilters(i);
  }
  return PatchResult::Ok;
}

void Patch::remove(size_t fixture) {
  if (!has(fixture)) return;
  const Entry& entry = whole(fixture);
  for (size_t i = entry.profile.sectionCount; i > 0; --i) release(entry.sections[i - 1]);
}

void Patch::release(size_t index) {
  entries_[index].used = false;
  while (size_ > 0 && !entries_[size_ - 1].used) --size_;
}

// A shared dimmer follows the brightest section. The others get darker with
// their own channels, so that the light has the finest steps where it matters.
//
// Filters also take over the task of a missing dimmer. But they do not move
// while a shared dimmer or a shutter stops the light anyway.
bool Patch::write(size_t fixture, const FixtureStates& states, Universe& universe) const {
  if (!isFixture(fixture)) return false;
  const FixtureProfile& profile = entries_[fixture].profile;
  const std::array<uint8_t, kMaxSections>& sections = entries_[fixture].sections;
  const size_t start = entries_[fixture].address.index();

  CapabilitySet shared;
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    if (profile.mappings[i].section == ChannelMapping::kShared) {
      shared.add(profile.mappings[i].capability);
    }
  }
  const bool sharesDimmer = shared.has(Capability::Dimmer);
  const bool sharesShutter = shared.has(Capability::Shutter);

  std::array<uint16_t, kMaxSections> levels{};
  std::array<bool, kMaxSections> hasDimmer{};
  uint16_t brightest = 0;
  bool isOpen = false;
  for (size_t i = 0; i < profile.mappingCount; ++i) {
    const ChannelMapping& mapping = profile.mappings[i];
    if (mapping.section != ChannelMapping::kShared && mapping.capability == Capability::Dimmer) {
      hasDimmer[mapping.section] = true;
    }
  }
  for (size_t i = 0; i < profile.sectionCount; ++i) {
    const FixtureState& state = states[sections[i]];
    const CapabilitySet capabilities = entries_[sections[i]].capabilities;
    const bool isClosed = sharesShutter && state.get(Capability::Shutter) == 0;
    levels[i] = isClosed ? uint16_t{0} : state.get(Capability::Dimmer);
    if (sharesDimmer && capabilities.has(Capability::Dimmer)) {
      brightest = std::max(brightest, levels[i]);
    }
    if (sharesShutter && capabilities.has(Capability::Shutter) && !isClosed) isOpen = true;
  }
  if (sharesDimmer && brightest > 0) {
    for (uint16_t& level : levels) {
      level = static_cast<uint16_t>(
          std::min<uint32_t>(uint32_t{level} * kFullValue / brightest, kFullValue));
    }
  }

  std::array<bool, kMaxSections> isStopped{};
  for (size_t i = 0; i < profile.sectionCount; ++i) {
    const CapabilitySet capabilities = entries_[sections[i]].capabilities;
    const bool isClosed =
        sharesShutter ? !isOpen : states[sections[i]].get(Capability::Shutter) == 0;
    isStopped[i] = (capabilities.has(Capability::Shutter) && isClosed) ||
                   (sharesDimmer && capabilities.has(Capability::Dimmer) && brightest == 0);
  }

  for (size_t i = 0; i < profile.mappingCount; ++i) {
    const ChannelMapping& mapping = profile.mappings[i];
    const bool isShared = mapping.section == ChannelMapping::kShared;
    const size_t channel = start + mapping.offset;
    uint16_t value = 0;
    if (mapping.capability == Capability::Dimmer) {
      value = isShared ? brightest : levels[mapping.section];
    } else if (mapping.capability == Capability::Shutter && isShared) {
      value = isOpen ? 1 : 0;
    } else {
      value = states[sections[mapping.section]].get(mapping.capability);
    }

    if (mapping.capability == Capability::Shutter) {
      universe.set(channel, value ? profile.shutterOpen : profile.shutterClosed);
      continue;
    }
    if (isBeam(mapping.capability)) {
      const BeamRange& range = profile.beam[mapping.capability];
      if (mapping.capability == Capability::Prism) {
        universe.set(channel, value ? range.high : range.low);
      } else if (isRotation(mapping.capability) && value == 0) {
        universe.set(channel, range.stop);
      } else if (mapping.fineOffset == ChannelMapping::kNoFine) {
        universe.set(channel, range.toDmx(value));
      } else {
        const uint16_t fine = range.toFineDmx(value);
        universe.set(channel, static_cast<uint8_t>(fine >> 8));
        universe.set(start + static_cast<size_t>(mapping.fineOffset),
                     static_cast<uint8_t>(fine & 0xFF));
      }
      continue;
    }
    if (isDiscrete(mapping.capability)) {
      universe.set(channel, static_cast<uint8_t>(value));
      continue;
    }
    if (mapping.capability == Capability::Dimmer && !profile.dimmer.isFull()) {
      universe.set(channel, profile.dimmer.toDmx(value));
      continue;
    }
    if (isEmitter(mapping.capability) && !hasDimmer[mapping.section] &&
        !(mapping.isFilter && isStopped[mapping.section])) {
      value = scale(value, levels[mapping.section]);
    }
    if (mapping.isFilter) value = static_cast<uint16_t>(kFullValue - value);
    universe.set(channel, static_cast<uint8_t>(value >> 8));
    if (mapping.fineOffset != ChannelMapping::kNoFine) {
      universe.set(start + static_cast<size_t>(mapping.fineOffset),
                   static_cast<uint8_t>(value & 0xFF));
    }
  }
  for (size_t i = 0; i < profile.fixedCount; ++i) {
    universe.set(start + profile.fixedChannels[i].offset, profile.fixedChannels[i].value);
  }
  return true;
}

}  // namespace uniglow

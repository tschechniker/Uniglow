// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/fixtures.h"

namespace uniglow {

namespace {

uint16_t scale(uint16_t value, uint16_t factor) {
  return static_cast<uint16_t>((uint32_t{value} * factor + kFullValue / 2) / kFullValue);
}

}  // namespace

bool FixtureProfile::has(Capability capability) const {
  for (size_t i = 0; i < mappingCount && i < mappings.size(); ++i) {
    if (mappings[i].capability == capability) return true;
  }
  return false;
}

bool FixtureProfile::isValid() const {
  if (footprint < 1 || footprint > kUniverseSize) return false;
  if (mappingCount < 1 || mappingCount > mappings.size()) return false;

  const auto uses = [](const ChannelMapping& mapping, int32_t offset) {
    return mapping.offset == offset || mapping.fineOffset == offset;
  };
  for (size_t i = 0; i < mappingCount; ++i) {
    const ChannelMapping& mapping = mappings[i];
    const bool hasFine = mapping.fineOffset != ChannelMapping::kNoFine;
    if (static_cast<size_t>(mapping.capability) >= kCapabilityCount) return false;
    if (mapping.offset >= footprint) return false;
    if (hasFine) {
      if (mapping.fineOffset < 0 || mapping.fineOffset >= footprint) return false;
      if (mapping.fineOffset == mapping.offset) return false;
      if (isDiscrete(mapping.capability)) return false;
    }
    for (size_t j = 0; j < i; ++j) {
      if (mappings[j].capability == mapping.capability) return false;
      if (uses(mappings[j], mapping.offset)) return false;
      if (hasFine && uses(mappings[j], mapping.fineOffset)) return false;
    }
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

  const size_t start = address.index();
  const size_t end = start + profile.footprint;
  if (end > kUniverseSize) return PatchResult::OutOfRange;

  for (size_t i = 0; i < size_; ++i) {
    if (!entries_[i].used || i == fixture) continue;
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
  entries_[fixture].used = true;
  entries_[fixture].profile = profile;
  entries_[fixture].address = address;
  if (fixture >= size_) size_ = fixture + 1;
  return PatchResult::Ok;
}

void Patch::remove(size_t fixture) {
  if (!has(fixture)) return;
  entries_[fixture].used = false;
  while (size_ > 0 && !entries_[size_ - 1].used) --size_;
}

bool Patch::write(size_t fixture, const FixtureState& state, Universe& universe) const {
  if (!has(fixture)) return false;
  const FixtureProfile& profile = entries_[fixture].profile;
  const size_t start = entries_[fixture].address.index();
  const bool emulateDimmer = !profile.has(Capability::Dimmer);

  for (size_t i = 0; i < profile.mappingCount; ++i) {
    const ChannelMapping& mapping = profile.mappings[i];
    uint16_t value = state.get(mapping.capability);

    if (mapping.capability == Capability::Shutter) {
      universe.set(start + mapping.offset, value ? profile.shutterOpen : profile.shutterClosed);
      continue;
    }
    if (isDiscrete(mapping.capability)) {
      universe.set(start + mapping.offset, static_cast<uint8_t>(value));
      continue;
    }
    if (emulateDimmer && isEmitter(mapping.capability)) {
      value = scale(value, state.get(Capability::Dimmer));
    }
    universe.set(start + mapping.offset, static_cast<uint8_t>(value >> 8));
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

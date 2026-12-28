// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#include "uniglow/dmx.h"

namespace uniglow {

// The timing of a DMX512 signal. Everything is counted in bits, so that no
// value is rounded.
struct DmxTiming {
  static constexpr uint32_t kBitsPerSecond = 250000;
  static constexpr uint32_t kBitUs = 1000000 / kBitsPerSecond;
  // The start code and all channels.
  static constexpr size_t kSlots = 1 + kUniverseSize;
  static constexpr uint32_t kBitsPerSlot = 1 + 8 + 2;  // start, data, stop

  static constexpr uint32_t kBreakBits = 50;
  static constexpr uint32_t kMarkBits = 25;  // mark after break

  static constexpr uint32_t kBreakUs = kBreakBits * kBitUs;
  static constexpr uint32_t kMarkUs = kMarkBits * kBitUs;
  static constexpr uint32_t kSlotUs = kBitsPerSlot * kBitUs;
  static constexpr uint32_t kSlotsUs = static_cast<uint32_t>(kSlots) * kSlotUs;
  static constexpr uint32_t kFrameUs = kBreakUs + kMarkUs + kSlotsUs;
  static constexpr uint32_t kPeriodUs = 25000;  // 40 frames per second
  static constexpr uint32_t kReserveUs = kPeriodUs - kFrameUs;

  // What ANSI E1.11 requires from a transmitter.
  static constexpr uint32_t kMinBreakUs = 92;
  static constexpr uint32_t kMinMarkUs = 12;
  static constexpr uint32_t kMinPeriodUs = 1204;
};

static_assert(DmxTiming::kBitUs * DmxTiming::kBitsPerSecond == 1000000);
static_assert(DmxTiming::kBreakUs >= 2 * DmxTiming::kMinBreakUs);
static_assert(DmxTiming::kMarkUs >= 2 * DmxTiming::kMinMarkUs);
static_assert(DmxTiming::kPeriodUs >= DmxTiming::kMinPeriodUs);
static_assert(DmxTiming::kFrameUs + 2000 <= DmxTiming::kPeriodUs, "late interrupts need a reserve");

}  // namespace uniglow

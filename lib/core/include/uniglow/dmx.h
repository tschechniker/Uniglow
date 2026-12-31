// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace uniglow {

constexpr size_t kUniverseSize = 512;

// A DMX address. People count from 1 to 512, the code from 0 to 511. This class
// is the only place that converts between the two.
class DmxAddress {
 public:
  // Returns nothing if the number is outside 1..512.
  static constexpr std::optional<DmxAddress> fromNumber(uint32_t number) {
    if (number < 1 || number > kUniverseSize) return std::nullopt;
    return DmxAddress(static_cast<uint16_t>(number - 1));
  }

  constexpr uint16_t number() const { return static_cast<uint16_t>(index_ + 1); }
  constexpr uint16_t index() const { return index_; }

 private:
  explicit constexpr DmxAddress(uint16_t index) : index_(index) {}
  uint16_t index_;
};

// The 512 channel values of one DMX universe, indexed from 0.
class Universe {
 public:
  void clear() {
    channels_.fill(0);
    usedSize_ = 0;
  }

  // Returns false and changes nothing if the index is outside the universe.
  bool set(size_t index, uint8_t value);

  // Returns 0 if the index is outside the universe.
  uint8_t get(size_t index) const;

  const uint8_t* data() const { return channels_.data(); }
  static constexpr size_t size() { return kUniverseSize; }

  // One more than the highest index that was set since the last clear(), whatever
  // its value is. All channels from there on are 0.
  size_t usedSize() const { return usedSize_; }

 private:
  std::array<uint8_t, kUniverseSize> channels_{};
  size_t usedSize_ = 0;
};

enum class DmxState : uint8_t {
  Simulated,  // no light receives anything
  Active,
  Failed,
};

// Implemented by each platform.
class DmxOutput {
 public:
  virtual ~DmxOutput() = default;

  // Sends one frame. Returns false if the frame was dropped.
  virtual bool send(const Universe& universe) = 0;

  virtual DmxState state() const = 0;
};

}  // namespace uniglow

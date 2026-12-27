// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

#include "uniglow/audio.h"

namespace uniglow {

// Where the light is in the music. Counts beats with a fraction of 32 bits.
struct BeatTime {
  static constexpr uint64_t kBeat = uint64_t{1} << 32;

  uint64_t position = 0;
  float bpm = 0.0F;
};

// Counts along with the beats. Never jumps and never runs backwards: if the
// music is somewhere else within the beat, the clock runs slightly faster or
// slower until both agree.
class BeatClock {
 public:
  static constexpr float kMaxBpm = 300.0F;
  static constexpr float kMaxCorrection = 0.125F;  // share of the speed

  // Runs with idleBpm in silence or with an uncertain tempo.
  void update(const AudioFeatures& features, uint32_t elapsedMs, float minConfidence,
              float idleBpm);

  const BeatTime& time() const { return time_; }
  bool followsMusic() const { return followsMusic_; }

 private:
  BeatTime time_;
  bool followsMusic_ = false;
};

// A repeating cycle of steps, for example the colors of a gradient. Each step
// takes a number of whole beats and ends exactly on a beat.
class BeatCycle {
 public:
  // Begins with the beat that is playing now.
  void start(const BeatTime& time);

  // If the steps would come faster than allowed, each one takes twice as many
  // beats, or four times and so on. That only changes between two steps.
  void advance(const BeatTime& time, uint32_t beatsPerStep, uint32_t steps,
               float maxStepsPerSecond);

  // Position within the cycle. The full range is one cycle.
  uint32_t value() const { return value_; }

 private:
  uint64_t stepStart_ = 0;
  uint32_t step_ = 0;
  uint32_t stretch_ = 0;  // 0: not known yet
  uint32_t value_ = 0;
};

}  // namespace uniglow

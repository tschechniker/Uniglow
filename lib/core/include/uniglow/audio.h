// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace uniglow {

// Delivers samples from a line input. Implemented by each platform.
class AudioInput {
 public:
  virtual ~AudioInput() = default;

  virtual uint32_t sampleRate() const = 0;

  // Copies up to count mono samples and returns how many were available. Never
  // blocks: the audio analysis must not delay the DMX output.
  virtual size_t read(int16_t* samples, size_t count) = 0;
};

// What the analysis knows about the music. Effects, scenes and reaction rules
// only ever see these values, never samples.
struct AudioFeatures {
  float level = 0.0F;  // 0..1, like the three bands
  float bass = 0.0F;
  float mid = 0.0F;
  float treble = 0.0F;
  // Counts all beats so far and wraps around. A counter instead of a flag,
  // because the analysis and the light run at different rates.
  uint32_t beatCount = 0;
  float beatPhase = 0.0F;  // 0 on a beat, just below 1 right before the next
  float bpm = 0.0F;
  float bpmConfidence = 0.0F;  // 0..1
  bool silence = true;
};

// Delivers features: the real analysis later, a simulation for now.
class FeatureSource {
 public:
  virtual ~FeatureSource() = default;
  virtual AudioFeatures update(uint32_t nowMs) = 0;
};

// Plays a steady beat without any audio, for tests and the demo.
class SimulatedFeatures : public FeatureSource {
 public:
  static constexpr float kMaxBpm = 300.0F;

  // 0 stops the beat. The position within the beat is kept.
  void setBpm(float bpm);
  void setConfidence(float confidence);
  // Loudness, 0..1. 0 is the same as silence.
  void setLevel(float level);
  void setSilence(bool silence) { silence_ = silence; }

  AudioFeatures update(uint32_t nowMs) override;

 private:
  uint32_t milliBpm_ = 120000;
  float confidence_ = 1.0F;
  float level_ = 1.0F;
  bool silence_ = false;
  bool started_ = false;
  uint32_t lastMs_ = 0;
  uint64_t position_ = 0;  // within the beat, in ms * milliBpm
  uint32_t beatCount_ = 0;
};

}  // namespace uniglow

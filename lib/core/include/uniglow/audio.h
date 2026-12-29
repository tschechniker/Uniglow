// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string_view>

#include "uniglow/beat_tracker.h"
#include "uniglow/energy.h"
#include "uniglow/fft.h"
#include "uniglow/sound_profile.h"

namespace uniglow {

// What the analysis knows about the music. Effects, scenes and reaction rules
// only ever see these values, never samples.
struct AudioFeatures {
  // 0..1, how loud the source really is. Shows whether it is set correctly.
  float level = 0.0F;
  // 0..1, compared to the loudest part of the last seconds.
  float bass = 0.0F;
  float mid = 0.0F;
  float treble = 0.0F;
  // Counts all beats so far and wraps around. A counter instead of a flag,
  // because the analysis and the light run at different rates.
  uint32_t beatCount = 0;
  float beatPhase = 0.0F;  // 0 on a beat, just below 1 right before the next
  float bpm = 0.0F;
  float bpmConfidence = 0.0F;  // 0..1
  // 0..1, how much the sound differs from the minutes before. High while a new
  // song is blended in.
  float soundChange = 0.0F;
  // 0..1, how powerful the music feels, averaged over about 10 seconds and
  // compared to the last minutes. Does not depend on the volume.
  float energy = 0.0F;
  bool silence = true;
};

// Delivers features depending on the time.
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
  // Loudness and energy, 0..1. 0 is the same as silence.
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

// Turns samples into features. Measures time in samples and never allocates
// memory. The object takes about 65 KB.
class AudioAnalysis {
 public:
  explicit AudioAnalysis(uint32_t sampleRate);

  // Forgets everything, for example after a pause or for another source.
  void reset();

  // Takes the next mono samples, any number of them. The features change after
  // every kHop samples.
  static constexpr size_t kHop = Fft::kSize / 2;
  const AudioFeatures& process(const int16_t* samples, size_t count);
  const AudioFeatures& features() const { return features_; }

 private:
  void finishHop();
  void updateBands(bool isQuiet);
  void updateBeat();
  void updateSound(bool isQuiet);
  void updateEnergy(bool isQuiet);

  float hopSeconds_;
  float dcFilter_;
  size_t bassEnd_;  // the first frequency above the bass
  size_t midEnd_;
  Fft fft_;
  Fft::Input window_;
  Fft::Input history_{};  // the previous hop and then the current one
  Fft::Input windowed_{};
  Fft::Spectrum spectrum_{};
  size_t filled_ = 0;  // samples in the current hop
  float reference_;    // in decibels, stands for a full band
  BeatTracker tracker_;
  SoundProfile profile_;
  EnergyMeter energy_;
  float lastInput_ = 0.0F;
  float lastOutput_ = 0.0F;
  bool started_ = false;
  float quietSeconds_ = 0.0F;
  AudioFeatures features_;
};

// Hands the latest features from the audio thread to the render thread.
class FeatureLatch {
 public:
  void write(const AudioFeatures& features);

  // Never waits. Leaves the features as they are if the other thread is busy.
  void read(AudioFeatures& features) const;

 private:
  mutable std::mutex mutex_;
  AudioFeatures features_;
};

// Text from the audio system in a fixed buffer.
class AudioText {
 public:
  static constexpr size_t kMaxBytes = 128;

  // Returns false and changes nothing if the text is empty, too long or not
  // printable UTF-8.
  bool set(std::string_view text);
  void clear() { text_[0] = '\0'; }

  bool isEmpty() const { return text_[0] == '\0'; }
  std::string_view view() const { return text_.data(); }

 private:
  std::array<char, kMaxBytes + 1> text_{};
};

enum class AudioSourceKind : uint8_t {
  Input,     // something is connected to this computer
  Playback,  // what this computer plays
};

struct AudioSource {
  AudioText id;    // stays the same after a restart
  AudioText name;  // for people
  AudioSourceKind kind = AudioSourceKind::Input;
};

enum class AudioState : uint8_t {
  Simulated,
  Connecting,
  Running,
  Missing,      // the source is not connected
  Unavailable,  // the audio system does not answer
  Failed,       // the audio system refuses the source
};

// The sources of music that a platform offers. The platform listens to the
// chosen one in a thread of its own, analyses it and tries again on its own if
// it fails. Nothing here may wait for the audio system.
class AudioSources {
 public:
  virtual ~AudioSources() = default;

  // --- API thread ---

  // False if the audio system does not answer. Then there are no sources.
  virtual bool isAvailable() const = 0;
  // Returns false behind the last source.
  virtual bool get(size_t index, AudioSource& source) const = 0;
  // Listens to this source, also if it does not exist yet. An empty id stops.
  virtual void select(std::string_view id) = 0;

  // --- Render thread ---

  virtual AudioState state() const = 0;
  // Grows whenever the list of sources changes.
  virtual uint32_t revision() const = 0;
  // Silence unless the state is Running.
  virtual void read(AudioFeatures& features) const = 0;
};

}  // namespace uniglow

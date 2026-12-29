// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "uniglow/audio.h"

// The part of the sound interface of the Linux kernel that is needed to record,
// without the ALSA library.
namespace uniglow::alsa {

// All ids of these sources begin with it.
constexpr std::string_view kIdPrefix = "alsa:";

// How the kernel is called. Tests replace it with simulated sound cards.
class Kernel {
 public:
  virtual ~Kernel() = default;
  // Like the functions of the system: -1 and errno after a problem.
  virtual int open(const std::string& path, int flags) = 0;
  virtual int control(int file, unsigned long request, void* argument) = 0;
  virtual void close(int file) = 0;
};

class LinuxKernel : public Kernel {
 public:
  int open(const std::string& path, int flags) override;
  int control(int file, unsigned long request, void* argument) override;
  void close(int file) override;
};

// How samples arrive, all channels of one frame next to each other.
struct Format {
  enum class Sample : uint8_t { Bits16, Bits24, Bits24In32, Bits32 };  // little-endian

  Sample sample = Sample::Bits16;
  uint32_t channels = 1;
  uint32_t rate = 0;  // of the device, in Hz

  size_t frameBytes() const;
};

// Turns the frames of a device into mono samples with 16 bits. Fast devices are
// slowed down, because the analysis expects 32 to 48 kHz.
class Mixer {
 public:
  explicit Mixer(const Format& format);

  uint32_t rate() const { return format_.rate / step_; }
  // Writes at most as many samples as there are frames and returns their number.
  size_t mix(const uint8_t* bytes, size_t frames, int16_t* samples);

 private:
  Format format_;
  uint32_t step_;  // frames for one sample
  uint32_t used_ = 0;
  int64_t sum_ = 0;
};

struct Input {
  AudioSource source;
  std::string path;
};

struct InputList {
  std::vector<Input> inputs;
  bool isDenied = false;  // there is a sound card, but this user must not use it
};

// Devices are files in this directory, usually /dev/snd.
InputList findInputs(Kernel& kernel, const std::string& directory);

enum class Problem : uint8_t {
  None,
  Gone,    // not connected any more
  Failed,  // busy, not allowed or without a usable format
};

// Records from one device until it is closed.
class Recorder {
 public:
  explicit Recorder(Kernel& kernel) : kernel_(kernel) {}
  ~Recorder() { close(); }
  Recorder(const Recorder&) = delete;
  Recorder& operator=(const Recorder&) = delete;

  Problem open(const std::string& path);
  void close();
  bool isOpen() const { return file_ >= 0; }
  int file() const { return file_; }  // to wait for samples
  const Format& format() const { return format_; }

  // Never waits. Reads up to this many frames, 0 if there are none yet.
  Problem read(uint8_t* bytes, size_t frames, size_t& count);

 private:
  Problem configure();
  bool start();

  Kernel& kernel_;
  int file_ = -1;
  Format format_;
};

}  // namespace uniglow::alsa

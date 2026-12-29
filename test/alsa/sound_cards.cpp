// SPDX-License-Identifier: GPL-3.0-or-later
#include <fcntl.h>
#include <sound/asound.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "platform/linux/alsa_device.h"
#include "platform/linux/alsa_sources.h"
#include "platform/linux/linux_audio_sources.h"

using namespace uniglow;
using namespace uniglow::alsa;

#define CHECK(condition)                                               \
  do {                                                                 \
    if (!(condition)) {                                                \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);      \
      std::exit(1);                                                    \
    }                                                                  \
  } while (false)

using Milliseconds = std::chrono::milliseconds;

// --- Simulated kernel ---

struct Device {
  std::string name = "USB Audio";
  bool canRecord = true;
  std::vector<int> formats = {SNDRV_PCM_FORMAT_S16_LE};
  unsigned minChannels = 2;
  unsigned maxChannels = 2;
  std::vector<unsigned> rates = {44100, 48000};
  unsigned maxPeriod = 4096;
  int openError = 0;
  int readError = 0;     // once
  bool isStuck = false;  // never delivers samples
};

struct Card {
  std::string id;
  std::string name;
  std::vector<Device> devices;
  int openError = 0;
};

// Behaves like the kernel: narrows the possibilities, and plays a tone of 1 kHz
// with half of the full scale on all channels.
class FakeKernel : public Kernel {
 public:
  std::map<int, Card> cards;  // by number, only changed with the lock
  std::mutex mutex;

  int openRecordings() {
    const std::lock_guard<std::mutex> lock(mutex);
    return static_cast<int>(recordings_.size());
  }

  int open(const std::string& path, int flags) override {
    const std::lock_guard<std::mutex> lock(mutex);
    CHECK((flags & O_NONBLOCK) && (flags & O_CLOEXEC));
    int card = -1;
    int device = -1;
    const bool isControl = std::sscanf(path.c_str(), "/fake/controlC%d", &card) == 1;
    if (!isControl) {
      char end = 0;
      CHECK(std::sscanf(path.c_str(), "/fake/pcmC%dD%d%c", &card, &device, &end) == 3 && end == 'c');
    }
    const auto found = cards.find(card);
    if (found == cards.end()) return fail(ENOENT);
    const int error =
        isControl ? found->second.openError
                  : found->second.devices[static_cast<size_t>(device)].openError;
    if (error != 0) return fail(error);
    const int file = ::eventfd(0, EFD_CLOEXEC);
    forget(file);  // the number may have belonged to a closed one
    if (isControl) {
      controls_[file] = card;
    } else {
      recordings_[file] = {card, device};
    }
    return file;
  }

  int control(int file, unsigned long request, void* argument) override {
    const std::lock_guard<std::mutex> lock(mutex);
    if (controls_.count(file) > 0) return describe(controls_[file], request, argument);
    CHECK(recordings_.count(file) > 0);
    Recording& recording = recordings_[file];
    const auto card = cards.find(recording.card);
    if (card == cards.end()) return fail(ENODEV);
    return record(recording, card->second.devices[static_cast<size_t>(recording.device)], request,
                  argument);
  }

  void close(int file) override {
    const std::lock_guard<std::mutex> lock(mutex);
    forget(file);
    ::close(file);
  }

 private:
  struct Recording {
    int card = 0;
    int device = 0;
    int format = 0;
    unsigned channels = 0;
    unsigned rate = 0;
    bool isPrepared = false;
    bool isRunning = false;
    std::chrono::steady_clock::time_point start{};
    uint64_t position = 0;
  };

  static int fail(int error) {
    errno = error;
    return -1;
  }

  void forget(int file) {
    controls_.erase(file);
    recordings_.erase(file);
  }

  template <size_t N>
  static void copy(unsigned char (&target)[N], const std::string& text) {
    std::memcpy(target, text.data(), std::min(N, text.size()));
  }

  int describe(int number, unsigned long request, void* argument) {
    const Card& card = cards.at(number);
    const auto count = static_cast<int>(card.devices.size());
    if (request == SNDRV_CTL_IOCTL_CARD_INFO) {
      auto& info = *static_cast<snd_ctl_card_info*>(argument);
      copy(info.id, card.id);
      copy(info.name, card.name);
      return 0;
    }
    if (request == SNDRV_CTL_IOCTL_PCM_NEXT_DEVICE) {
      int& device = *static_cast<int*>(argument);
      device = device + 1 < count ? device + 1 : -1;
      return 0;
    }
    CHECK(request == SNDRV_CTL_IOCTL_PCM_INFO);
    auto& info = *static_cast<snd_pcm_info*>(argument);
    CHECK(info.stream == SNDRV_PCM_STREAM_CAPTURE);
    const Device& device = card.devices.at(info.device);
    if (!device.canRecord) return fail(ENOENT);
    copy(info.name, device.name);
    return 0;
  }

  static snd_interval& interval(snd_pcm_hw_params& params, int parameter) {
    return params.intervals[parameter - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
  }

  static bool narrow(snd_interval& interval, unsigned min, unsigned max) {
    interval.min = std::max(interval.min, min);
    interval.max = std::min(interval.max, max);
    return interval.min <= interval.max;
  }

  static bool refine(const Device& device, snd_pcm_hw_params& params) {
    if ((params.masks[SNDRV_PCM_HW_PARAM_ACCESS].bits[0] &
         1U << SNDRV_PCM_ACCESS_RW_INTERLEAVED) == 0) {
      return false;
    }
    snd_mask formats{};
    for (const int format : device.formats) {
      formats.bits[format / 32] |= 1U << format % 32;
    }
    bool hasFormat = false;
    snd_mask& wanted = params.masks[SNDRV_PCM_HW_PARAM_FORMAT];
    for (size_t i = 0; i < std::size(formats.bits); ++i) {
      wanted.bits[i] &= formats.bits[i];
      hasFormat = hasFormat || wanted.bits[i] != 0;
    }
    snd_interval& rate = interval(params, SNDRV_PCM_HW_PARAM_RATE);
    unsigned lowest = ~0U;
    unsigned highest = 0;
    for (const unsigned one : device.rates) {
      if (one < rate.min || one > rate.max) continue;
      lowest = std::min(lowest, one);
      highest = std::max(highest, one);
    }
    return hasFormat && lowest <= highest && narrow(rate, lowest, highest) &&
           narrow(interval(params, SNDRV_PCM_HW_PARAM_CHANNELS), device.minChannels,
                  device.maxChannels) &&
           narrow(interval(params, SNDRV_PCM_HW_PARAM_PERIOD_SIZE), 32, device.maxPeriod) &&
           narrow(interval(params, SNDRV_PCM_HW_PARAM_BUFFER_SIZE), 64, 8192);
  }

  int record(Recording& recording, Device& device, unsigned long request, void* argument) {
    switch (request) {
      case SNDRV_PCM_IOCTL_HW_REFINE:
        return refine(device, *static_cast<snd_pcm_hw_params*>(argument)) ? 0 : fail(EINVAL);
      case SNDRV_PCM_IOCTL_HW_PARAMS: {
        auto& params = *static_cast<snd_pcm_hw_params*>(argument);
        if (!refine(device, params)) return fail(EINVAL);
        for (const int format : device.formats) {
          const snd_mask& mask = params.masks[SNDRV_PCM_HW_PARAM_FORMAT];
          if (mask.bits[format / 32] & 1U << format % 32) recording.format = format;
        }
        recording.channels = interval(params, SNDRV_PCM_HW_PARAM_CHANNELS).min;
        recording.rate = interval(params, SNDRV_PCM_HW_PARAM_RATE).min;
        return 0;
      }
      case SNDRV_PCM_IOCTL_SW_PARAMS:
        return static_cast<snd_pcm_sw_params*>(argument)->avail_min > 0 ? 0 : fail(EINVAL);
      case SNDRV_PCM_IOCTL_PREPARE:
        recording.isPrepared = true;
        return 0;
      case SNDRV_PCM_IOCTL_START:
        if (!recording.isPrepared) return fail(EBADFD);
        recording.isRunning = true;
        recording.position = 0;
        recording.start = std::chrono::steady_clock::now();
        ::eventfd_write(fileOf(recording), 1);  // from now on, poll() returns at once
        return 0;
      case SNDRV_PCM_IOCTL_READI_FRAMES:
        return read(recording, device, *static_cast<snd_xferi*>(argument));
      default:
        CHECK(false);
    }
    return fail(ENOTTY);
  }

  int fileOf(const Recording& recording) const {
    for (const auto& [file, one] : recordings_) {
      if (&one == &recording) return file;
    }
    return -1;
  }

  int read(Recording& recording, Device& device, snd_xferi& transfer) {
    if (device.readError != 0) {
      const int error = std::exchange(device.readError, 0);
      recording.isPrepared = recording.isRunning = false;
      return fail(error);
    }
    if (!recording.isRunning) return fail(EBADFD);
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - recording.start;
    const auto due = static_cast<uint64_t>(time.count() * recording.rate);
    if (device.isStuck || due <= recording.position) {
      std::this_thread::sleep_for(Milliseconds(1));  // instead of a real interrupt
      return fail(EAGAIN);
    }
    const uint64_t count = std::min<uint64_t>(due - recording.position, transfer.frames);
    auto* bytes = static_cast<uint8_t*>(transfer.buf);
    for (uint64_t i = 0; i < count; ++i, ++recording.position) {
      const double turn = static_cast<double>(recording.position) * 1000.0 / recording.rate;
      const double value = 0.5 * std::sin(6.283185307179586 * turn);
      for (unsigned channel = 0; channel < recording.channels; ++channel) {
        bytes = put(bytes, recording.format, value);
      }
    }
    transfer.result = static_cast<snd_pcm_sframes_t>(count);
    return 0;
  }

  static uint8_t* put(uint8_t* bytes, int format, double value) {
    const bool is16 = format == SNDRV_PCM_FORMAT_S16_LE;
    const bool is32 = format == SNDRV_PCM_FORMAT_S32_LE;
    const int size = is16 ? 2 : format == SNDRV_PCM_FORMAT_S24_3LE ? 3 : 4;
    const double scale = is16 ? 32767.0 : is32 ? 2147483647.0 : 8388607.0;
    const auto sample = static_cast<uint32_t>(static_cast<int32_t>(value * scale));
    for (int i = 0; i < size; ++i) *bytes++ = static_cast<uint8_t>(sample >> 8 * i);
    return bytes;
  }

  std::map<int, int> controls_;  // file -> card
  std::map<int, Recording> recordings_;
};

// --- Devices ---

static void testMixer() {
  int16_t samples[4] = {};
  const uint8_t stereo[] = {0x00, 0x10, 0x00, 0x20, 0x00, 0x80, 0x00, 0x80};
  CHECK(Mixer({Format::Sample::Bits16, 2, 48000}).mix(stereo, 2, samples) == 2);
  CHECK(samples[0] == 0x1800 && samples[1] == -32768);

  const uint8_t packed[] = {0xFF, 0x34, 0x12, 0x00, 0x00, 0x80};
  CHECK(Mixer({Format::Sample::Bits24, 1, 48000}).mix(packed, 2, samples) == 2);
  CHECK(samples[0] == 0x1234 && samples[1] == -32768);
  const uint8_t padded[] = {0xFF, 0x34, 0x12, 0xAB, 0x00, 0x00, 0x80, 0xCD};  // unused bytes
  CHECK(Mixer({Format::Sample::Bits24In32, 1, 48000}).mix(padded, 2, samples) == 2);
  CHECK(samples[0] == 0x1234 && samples[1] == -32768);
  const uint8_t wide[] = {0xFF, 0xFF, 0x34, 0x12, 0x00, 0x00, 0x00, 0x80};
  CHECK(Mixer({Format::Sample::Bits32, 1, 48000}).mix(wide, 2, samples) == 2);
  CHECK(samples[0] == 0x1234 && samples[1] == -32768);

  // Two of eight channels are as loud as in stereo. More never overflow.
  const uint8_t two[16] = {0x00, 0x10, 0x00, 0x20};
  CHECK(Mixer({Format::Sample::Bits16, 8, 48000}).mix(two, 1, samples) == 1);
  CHECK(samples[0] == 0x1800);
  uint8_t full[16];
  for (int i = 0; i < 16; ++i) full[i] = i % 2 == 0 ? 0xFF : 0x7F;
  Mixer({Format::Sample::Bits16, 8, 48000}).mix(full, 1, samples);
  CHECK(samples[0] == 32767);

  // Fast devices: also if a sample is split between two calls.
  Mixer fast({Format::Sample::Bits16, 1, 96000});
  CHECK(fast.rate() == 48000);
  const uint8_t mono[] = {0x00, 0x10, 0x00, 0x20, 0x00, 0x30};
  CHECK(fast.mix(mono, 3, samples) == 1 && samples[0] == 0x1800);
  CHECK(fast.mix(mono, 1, samples) == 1 && samples[0] == 0x2000);
  CHECK(Mixer({Format::Sample::Bits16, 1, 44100}).rate() == 44100);
  CHECK(Mixer({Format::Sample::Bits16, 1, 176400}).rate() == 44100);
  CHECK(Mixer({Format::Sample::Bits16, 1, 192000}).rate() == 48000);
}

static void testFindsInputs() {
  FakeKernel kernel;
  CHECK(findInputs(kernel, "/fake").inputs.empty());
  Device output;
  output.canRecord = false;
  Device second;
  second.name = "Card Line";
  kernel.cards[0] = {"Headphones", "bcm2835 Headphones", {output}, 0};
  kernel.cards[2] = {"CODEC", "Card", {output, Device(), second}, 0};
  kernel.cards[3] = {"Bad", std::string("\xFF\x01"), {Device()}, 0};
  kernel.cards[4] = {std::string(16, 'x'), std::string(32, 'y'), {Device()}, 0};  // no final zero
  InputList list = findInputs(kernel, "/fake");
  CHECK(!list.isDenied && list.inputs.size() == 4);
  CHECK(list.inputs[0].source.id.view() == "alsa:CODEC,1");
  CHECK(list.inputs[0].source.name.view() == "Card: USB Audio");
  CHECK(list.inputs[0].source.kind == AudioSourceKind::Input);
  CHECK(list.inputs[0].path == "/fake/pcmC2D1c");
  CHECK(list.inputs[1].source.name.view() == "Card Line");
  CHECK(list.inputs[2].source.name.view() == "alsa:Bad,0");
  CHECK(list.inputs[3].source.id.view() == "alsa:" + std::string(16, 'x') + ",0");

  kernel.cards[5] = {"Secret", "Secret", {Device()}, EACCES};
  list = findInputs(kernel, "/fake");
  CHECK(list.isDenied && list.inputs.size() == 4);
}

static Problem openDevice(const Device& device, Format& format) {
  FakeKernel kernel;
  kernel.cards[0] = {"Card", "Card", {device}, 0};
  Recorder recorder(kernel);
  const Problem problem = recorder.open("/fake/pcmC0D0c");
  format = recorder.format();
  CHECK(recorder.isOpen() == (problem == Problem::None));
  CHECK(kernel.openRecordings() == (problem == Problem::None ? 1 : 0));
  return problem;
}

static void testChoosesTheFormat() {
  Format format;
  Device device;
  CHECK(openDevice(device, format) == Problem::None);
  CHECK(format.sample == Format::Sample::Bits16 && format.channels == 2 && format.rate == 48000);

  device.formats = {SNDRV_PCM_FORMAT_S24_3LE};
  device.minChannels = device.maxChannels = 1;
  device.rates = {44100};
  CHECK(openDevice(device, format) == Problem::None);
  CHECK(format.sample == Format::Sample::Bits24 && format.channels == 1 && format.rate == 44100);
  CHECK(format.frameBytes() == 3);

  device.formats = {SNDRV_PCM_FORMAT_S24_LE, SNDRV_PCM_FORMAT_S32_LE};
  device.minChannels = device.maxChannels = 18;
  device.rates = {88200, 96000};
  device.maxPeriod = 256;  // shorter than Uniglow would like
  CHECK(openDevice(device, format) == Problem::None);
  CHECK(format.sample == Format::Sample::Bits32 && format.channels == 18 && format.rate == 96000);

  Device strange;
  strange.formats = {SNDRV_PCM_FORMAT_FLOAT_LE};
  CHECK(openDevice(strange, format) == Problem::Failed);
  strange = Device();
  strange.rates = {8000};
  CHECK(openDevice(strange, format) == Problem::Failed);
  strange = Device();
  strange.minChannels = strange.maxChannels = 1000;
  CHECK(openDevice(strange, format) == Problem::Failed);
  strange = Device();
  strange.openError = EBUSY;
  CHECK(openDevice(strange, format) == Problem::Failed);
  strange.openError = ENODEV;
  CHECK(openDevice(strange, format) == Problem::Gone);
}

// --- Sources ---

static bool waitFor(const std::function<bool()>& isTrue) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(15);
  while (std::chrono::steady_clock::now() < end) {
    if (isTrue()) return true;
    std::this_thread::sleep_for(Milliseconds(5));
  }
  return false;
}

static bool hears(const AudioSources& sources) {
  AudioFeatures features;
  sources.read(features);
  // Half of the full scale is 6 dB below it.
  return !features.silence && features.level > 0.85F && features.level < 0.95F &&
         features.mid > 0.9F && features.bass < 0.1F;
}

static bool isSilent(const AudioSources& sources) {
  AudioFeatures features;
  sources.read(features);
  return features.silence && features.level <= 0.0F;
}

static void testListens() {
  FakeKernel kernel;
  Device fast;
  fast.formats = {SNDRV_PCM_FORMAT_S24_LE};
  fast.rates = {96000};
  kernel.cards[1] = {"CODEC", "Card", {Device(), fast}, 0};
  std::atomic<bool> isAllowed{false};
  AlsaSources sources(kernel, "/fake", [&] { return isAllowed.load(); });
  sources.select("alsa:CODEC,0");
  std::this_thread::sleep_for(Milliseconds(400));
  AudioSource source;
  CHECK(!sources.isAvailable() && !sources.get(0, source) && kernel.openRecordings() == 0);

  isAllowed = true;
  CHECK(waitFor([&] { return sources.state() == AudioState::Running && hears(sources); }));
  CHECK(sources.isAvailable() && sources.get(1, source) && !sources.get(2, source));
  const uint32_t revision = sources.revision();

  sources.select("alsa:CODEC,1");
  CHECK(isSilent(sources));  // at once, nothing of the last source is left
  CHECK(waitFor([&] { return sources.state() == AudioState::Running && hears(sources); }));
  CHECK(kernel.openRecordings() == 1 && sources.revision() == revision);

  isAllowed = false;  // a sound service has started and needs the device
  CHECK(waitFor([&] { return kernel.openRecordings() == 0 && !sources.isAvailable(); }));
  CHECK(isSilent(sources) && sources.revision() > revision);
  isAllowed = true;
  CHECK(waitFor([&] { return hears(sources); }));

  sources.select("");
  CHECK(waitFor([&] { return kernel.openRecordings() == 0; }));
  CHECK(isSilent(sources));
}

static void testProblems() {
  FakeKernel kernel;
  const auto change = [&](const std::function<void()>& edit) {
    const std::lock_guard<std::mutex> lock(kernel.mutex);
    edit();
  };
  AlsaSources sources(kernel, "/fake", [] { return true; });
  const auto becomes = [&](AudioState state) {
    return waitFor([&] { return sources.state() == state; });
  };
  sources.select("alsa:CODEC,0");
  CHECK(becomes(AudioState::Missing));
  change([&] { kernel.cards[1] = {"CODEC", "Card", {Device()}, EACCES}; });
  CHECK(becomes(AudioState::Failed) && !sources.isAvailable());
  change([&] {
    kernel.cards[1].openError = 0;
    kernel.cards[1].devices[0].openError = EBUSY;
  });
  CHECK(waitFor([&] { return sources.isAvailable(); }) && becomes(AudioState::Failed));
  change([&] { kernel.cards[1].devices[0].openError = 0; });
  CHECK(waitFor([&] { return hears(sources); }));

  change([&] { kernel.cards[1].devices[0].readError = EPIPE; });  // too slow, continues
  std::this_thread::sleep_for(Milliseconds(200));
  CHECK(sources.state() == AudioState::Running && hears(sources));

  // Unplugged and connected again, now with another number.
  change([&] { kernel.cards.clear(); });
  CHECK(becomes(AudioState::Missing) && isSilent(sources));
  CHECK(waitFor([&] { return !sources.isAvailable(); }) && kernel.openRecordings() == 0);
  change([&] { kernel.cards[3] = {"CODEC", "Card", {Device()}, 0}; });
  CHECK(becomes(AudioState::Running) && waitFor([&] { return hears(sources); }));

  change([&] { kernel.cards[3].devices[0].isStuck = true; });
  CHECK(becomes(AudioState::Failed) && isSilent(sources));
}

// A sound service gets the device, also if it starts later.
static void testServiceComesFirst() {
  char directory[] = "/tmp/uniglow-XXXXXX";
  CHECK(::mkdtemp(directory));
  const std::string path = std::string(directory) + "/native";
  ::setenv("PULSE_SERVER", path.c_str(), 1);
  FakeKernel kernel;
  kernel.cards[1] = {"CODEC", "Card", {Device()}, 0};
  {
    LinuxAudioSources sources(kernel, "/fake");
    sources.select("alsa:CODEC,0");
    CHECK(waitFor([&] { return sources.state() == AudioState::Running && hears(sources); }));
    CHECK(sources.isAvailable());

    const int service = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    path.copy(address.sun_path, sizeof(address.sun_path) - 1);
    CHECK(::bind(service, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == 0);
    CHECK(::listen(service, 8) == 0);
    CHECK(waitFor([&] { return kernel.openRecordings() == 0 && !sources.isAvailable(); }));
    CHECK(isSilent(sources) && sources.state() != AudioState::Running);

    ::close(service);
    CHECK(waitFor([&] { return sources.isAvailable() && hears(sources); }));

    // A source of the service does not exist without it.
    sources.select("line");
    CHECK(waitFor([&] { return sources.state() == AudioState::Unavailable; }));
    CHECK(waitFor([&] { return kernel.openRecordings() == 0; }) && sources.isAvailable());
  }
  ::unlink(path.c_str());
  ::rmdir(directory);
}

int main() {
  testMixer();
  testFindsInputs();
  testChoosesTheFormat();
  testListens();
  testProblems();
  testServiceComesFirst();
}

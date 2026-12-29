// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/alsa_device.h"

#include <fcntl.h>
#include <sound/asound.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <limits>

namespace uniglow::alsa {

namespace {

constexpr int kMaxCards = 32;
constexpr int kMaxDevices = 32;  // of one card
constexpr uint32_t kMaxChannels = 64;
constexpr uint32_t kHighestRate = 48000;  // for the analysis
constexpr uint32_t kPeriodFrames = 512;   // at least, per kHighestRate

// The best one first.
constexpr struct {
  snd_pcm_format_t id;
  Format::Sample sample;
} kFormats[] = {{SNDRV_PCM_FORMAT_S16_LE, Format::Sample::Bits16},
                {SNDRV_PCM_FORMAT_S32_LE, Format::Sample::Bits32},
                {SNDRV_PCM_FORMAT_S24_3LE, Format::Sample::Bits24},
                {SNDRV_PCM_FORMAT_S24_LE, Format::Sample::Bits24In32}};
constexpr uint32_t kRates[] = {48000, 44100, 96000, 88200, 192000, 176400, 32000};

uint32_t stepFor(uint32_t rate) {
  return std::max<uint32_t>((rate + kHighestRate - 1) / kHighestRate, 1);
}

Problem problemOf(int error) {
  return error == ENODEV || error == ENOENT || error == ENXIO ? Problem::Gone : Problem::Failed;
}

snd_mask& maskOf(snd_pcm_hw_params& params, int parameter) {
  return params.masks[parameter - SNDRV_PCM_HW_PARAM_FIRST_MASK];
}

snd_interval& intervalOf(snd_pcm_hw_params& params, int parameter) {
  return params.intervals[parameter - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
}

void setMask(snd_pcm_hw_params& params, int parameter, unsigned value) {
  snd_mask& mask = maskOf(params, parameter);
  mask = {};
  mask.bits[value / 32] = 1U << value % 32;
}

bool hasBit(const snd_mask& mask, unsigned value) {
  return (mask.bits[value / 32] >> value % 32 & 1U) != 0;
}

void setInterval(snd_pcm_hw_params& params, int parameter, uint32_t min, uint32_t max) {
  snd_interval& interval = intervalOf(params, parameter);
  interval = {};
  interval.min = min;
  interval.max = max;
}

// Everything that a device could ever do.
snd_pcm_hw_params anyParams() {
  snd_pcm_hw_params params{};
  for (snd_mask& mask : params.masks) {
    std::fill(std::begin(mask.bits), std::end(mask.bits), ~0U);
  }
  for (snd_interval& interval : params.intervals) {
    interval.max = std::numeric_limits<unsigned>::max();
  }
  params.rmask = ~0U;
  params.info = ~0U;
  return params;
}

// Texts of the kernel end with a zero unless they fill the whole array.
template <size_t N>
std::string textOf(const unsigned char (&text)[N]) {
  const auto* const start = reinterpret_cast<const char*>(text);
  return {start, ::strnlen(start, N)};
}

int32_t readSample(const uint8_t* bytes, Format::Sample sample) {
  const auto join = [bytes](int first, int count) {
    uint32_t value = 0;
    for (int i = 0; i < count; ++i) value = value << 8 | bytes[first + count - 1 - i];
    return value;
  };
  uint32_t value = 0;
  switch (sample) {  // the upper 16 bits are enough
    case Format::Sample::Bits16:
      value = join(0, 2);
      break;
    case Format::Sample::Bits24:
    case Format::Sample::Bits24In32:
      value = join(1, 2);
      break;
    case Format::Sample::Bits32:
      value = join(2, 2);
      break;
  }
  return static_cast<int16_t>(static_cast<uint16_t>(value));
}

size_t sampleBytes(Format::Sample sample) {
  if (sample == Format::Sample::Bits16) return 2;
  return sample == Format::Sample::Bits24 ? 3 : 4;
}

}  // namespace

int LinuxKernel::open(const std::string& path, int flags) { return ::open(path.c_str(), flags); }

int LinuxKernel::control(int file, unsigned long request, void* argument) {
  return ::ioctl(file, request, argument);
}

void LinuxKernel::close(int file) { ::close(file); }

size_t Format::frameBytes() const { return sampleBytes(sample) * channels; }

// --- Mixer ---

Mixer::Mixer(const Format& format) : format_(format), step_(stepFor(format.rate)) {}

size_t Mixer::mix(const uint8_t* bytes, size_t frames, int16_t* samples) {
  const size_t size = sampleBytes(format_.sample);
  // Large interfaces have many inputs, of which usually only two are connected.
  // Dividing by all of them would make the music very quiet.
  const int64_t divisor = int64_t{std::min<uint32_t>(format_.channels, 2)} * step_;
  size_t count = 0;
  for (size_t frame = 0; frame < frames; ++frame) {
    for (uint32_t channel = 0; channel < format_.channels; ++channel, bytes += size) {
      sum_ += readSample(bytes, format_.sample);
    }
    if (++used_ < step_) continue;
    samples[count++] = static_cast<int16_t>(
        std::clamp<int64_t>(sum_ / divisor, std::numeric_limits<int16_t>::min(),
                            std::numeric_limits<int16_t>::max()));
    used_ = 0;
    sum_ = 0;
  }
  return count;
}

// --- Finding devices ---

static void addInputs(Kernel& kernel, const std::string& directory, int card, int control,
                      std::vector<Input>& inputs) {
  snd_ctl_card_info info{};
  if (kernel.control(control, SNDRV_CTL_IOCTL_CARD_INFO, &info) < 0) return;
  int device = -1;
  for (int i = 0; i < kMaxDevices; ++i) {
    if (kernel.control(control, SNDRV_CTL_IOCTL_PCM_NEXT_DEVICE, &device) < 0 || device < 0) return;
    snd_pcm_info pcm{};
    pcm.device = static_cast<unsigned>(device);
    pcm.stream = SNDRV_PCM_STREAM_CAPTURE;
    if (kernel.control(control, SNDRV_CTL_IOCTL_PCM_INFO, &pcm) < 0) continue;  // only plays

    Input input;
    // The number of a card may change with every start, its id does not.
    const std::string id = textOf(info.id) + "," + std::to_string(device);
    if (!input.source.id.set(std::string(kIdPrefix) + id)) continue;
    std::string name = textOf(pcm.name);
    const std::string cardName = textOf(info.name);
    if (name.compare(0, cardName.size(), cardName) != 0) name = cardName + ": " + name;
    if (!input.source.name.set(name)) {
      input.source.name = input.source.id;
    }
    input.path = directory + "/pcmC" + std::to_string(card) + "D" + std::to_string(device) + "c";
    inputs.push_back(input);
  }
}

InputList findInputs(Kernel& kernel, const std::string& directory) {
  InputList result;
  for (int card = 0; card < kMaxCards; ++card) {
    const int control = kernel.open(directory + "/controlC" + std::to_string(card),
                                    O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (control < 0) {
      if (errno == EACCES || errno == EPERM) result.isDenied = true;
      continue;
    }
    addInputs(kernel, directory, card, control, result.inputs);
    kernel.close(control);
  }
  return result;
}

// --- Recorder ---

Problem Recorder::open(const std::string& path) {
  close();
  // Otherwise the kernel would wait until a busy device is free.
  file_ = kernel_.open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
  if (file_ < 0) return problemOf(errno);
  const Problem problem = configure();
  if (problem != Problem::None) close();
  return problem;
}

void Recorder::close() {
  if (file_ >= 0) kernel_.close(file_);
  file_ = -1;
}

Problem Recorder::configure() {
  // Narrows the possibilities step by step. The kernel says what is left.
  snd_pcm_hw_params params = anyParams();
  setMask(params, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
  const auto refine = [&](snd_pcm_hw_params next) {
    next.rmask = ~0U;
    if (kernel_.control(file_, SNDRV_PCM_IOCTL_HW_REFINE, &next) < 0) return false;
    params = next;
    return true;
  };
  if (!refine(params)) return problemOf(errno);

  const auto* const format =
      std::find_if(std::begin(kFormats), std::end(kFormats), [&](const auto& candidate) {
        return hasBit(maskOf(params, SNDRV_PCM_HW_PARAM_FORMAT),
                      static_cast<unsigned>(candidate.id));
      });
  if (format == std::end(kFormats)) return Problem::Failed;
  setMask(params, SNDRV_PCM_HW_PARAM_FORMAT, static_cast<unsigned>(format->id));
  if (!refine(params)) return problemOf(errno);

  const snd_interval& possible = intervalOf(params, SNDRV_PCM_HW_PARAM_CHANNELS);
  const uint32_t channels = std::max(possible.min, std::min(possible.max, 2U));
  if (channels == 0 || channels > kMaxChannels) return Problem::Failed;
  setInterval(params, SNDRV_PCM_HW_PARAM_CHANNELS, channels, channels);
  if (!refine(params)) return problemOf(errno);

  const bool hasRate = std::any_of(std::begin(kRates), std::end(kRates), [&](uint32_t rate) {
    snd_pcm_hw_params next = params;
    setInterval(next, SNDRV_PCM_HW_PARAM_RATE, rate, rate);
    return refine(next);
  });
  if (!hasRate) return Problem::Failed;
  const uint32_t rate = intervalOf(params, SNDRV_PCM_HW_PARAM_RATE).min;

  // Fewer interrupts. The kernel takes the shortest period that is left and the
  // largest buffer. Not all devices can do that.
  snd_pcm_hw_params calm = params;
  snd_interval& period = intervalOf(calm, SNDRV_PCM_HW_PARAM_PERIOD_SIZE);
  period.min = std::max(period.min, kPeriodFrames * stepFor(rate));
  if (period.min <= period.max) refine(calm);
  params.rmask = ~0U;
  if (kernel_.control(file_, SNDRV_PCM_IOCTL_HW_PARAMS, &params) < 0) return problemOf(errno);
  format_ = {format->sample, channels, rate};

  snd_pcm_sw_params software{};
  software.period_step = 1;
  software.avail_min = intervalOf(params, SNDRV_PCM_HW_PARAM_PERIOD_SIZE).min;
  software.xfer_align = 1;
  software.start_threshold = 1;
  software.stop_threshold = intervalOf(params, SNDRV_PCM_HW_PARAM_BUFFER_SIZE).min;
  if (kernel_.control(file_, SNDRV_PCM_IOCTL_SW_PARAMS, &software) < 0 || !start()) {
    return problemOf(errno);
  }
  return Problem::None;
}

bool Recorder::start() {
  return kernel_.control(file_, SNDRV_PCM_IOCTL_PREPARE, nullptr) >= 0 &&
         kernel_.control(file_, SNDRV_PCM_IOCTL_START, nullptr) >= 0;
}

Problem Recorder::read(uint8_t* bytes, size_t frames, size_t& count) {
  count = 0;
  snd_xferi transfer{};
  transfer.buf = bytes;
  transfer.frames = frames;
  if (kernel_.control(file_, SNDRV_PCM_IOCTL_READI_FRAMES, &transfer) >= 0) {
    if (transfer.result > 0) count = std::min(static_cast<size_t>(transfer.result), frames);
    return Problem::None;
  }
  if (errno == EAGAIN || errno == EINTR) return Problem::None;
  // This thread was too slow, so some samples are lost.
  if (errno == EPIPE && start()) return Problem::None;
  return problemOf(errno);
}

}  // namespace uniglow::alsa

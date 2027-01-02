// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/simulated_firmware_target.h"

#include <csignal>
#include <utility>

namespace uniglow {

namespace {
constexpr size_t kMaxBytes = 3 * 1024 * 1024;  // like the partition of the ESP32
constexpr char kFirstByte = '\xE9';
}  // namespace

SimulatedFirmwareTarget::SimulatedFirmwareTarget(std::string path)
    : path_(std::move(path)), partPath_(path_ + ".part") {}

SimulatedFirmwareTarget::~SimulatedFirmwareTarget() { cancel(); }

bool SimulatedFirmwareTarget::begin(size_t bytes) {
  if (bytes > kMaxBytes) return false;
  file_ = std::fopen(partPath_.c_str(), "wb");
  isEmpty_ = true;
  return file_ != nullptr;
}

bool SimulatedFirmwareTarget::write(const char* data, size_t size) {
  if (isEmpty_ && size > 0 && data[0] != kFirstByte) return false;
  isEmpty_ = isEmpty_ && size == 0;
  return std::fwrite(data, 1, size, file_) == size;
}

bool SimulatedFirmwareTarget::finish() {
  const bool isWritten = std::fclose(std::exchange(file_, nullptr)) == 0;
  return isWritten && std::rename(partPath_.c_str(), path_.c_str()) == 0;
}

void SimulatedFirmwareTarget::cancel() {
  if (file_) std::fclose(std::exchange(file_, nullptr));
  std::remove(partPath_.c_str());
}

void SimulatedFirmwareTarget::restart() { std::raise(SIGTERM); }

}  // namespace uniglow

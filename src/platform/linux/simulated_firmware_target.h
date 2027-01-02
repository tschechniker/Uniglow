// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>
#include <string>

#include "uniglow/firmware.h"

namespace uniglow {

// Writes an update into a file, to test updates without an ESP32. Like there,
// an image starts with the byte 0xE9. Ends the program instead of restarting it.
class SimulatedFirmwareTarget : public FirmwareTarget {
 public:
  explicit SimulatedFirmwareTarget(std::string path);
  ~SimulatedFirmwareTarget() override;
  SimulatedFirmwareTarget(const SimulatedFirmwareTarget&) = delete;
  SimulatedFirmwareTarget& operator=(const SimulatedFirmwareTarget&) = delete;

  bool begin(size_t bytes) override;
  bool write(const char* data, size_t size) override;
  bool finish() override;
  void cancel() override;
  void restart() override;

 private:
  const std::string path_;
  const std::string partPath_;
  std::FILE* file_ = nullptr;
  bool isEmpty_ = true;
};

}  // namespace uniglow

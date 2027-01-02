// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "esp_ota_ops.h"
#include "uniglow/firmware.h"

namespace uniglow {

// Writes a new version into the app partition that is not running.
class OtaTarget : public FirmwareTarget {
 public:
  bool begin(size_t bytes) override;
  bool write(const char* data, size_t size) override;
  bool finish() override;
  void cancel() override;
  void restart() override;

 private:
  const esp_partition_t* partition_ = nullptr;
  esp_ota_handle_t handle_ = 0;
  bool isOpen_ = false;
};

}  // namespace uniglow

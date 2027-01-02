// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/esp32/ota_target.h"

#include "esp_log.h"
#include "esp_system.h"

namespace uniglow {

namespace {

constexpr char kTag[] = "ota";

bool succeeded(const char* step, esp_err_t error) {
  if (error == ESP_OK) return true;
  ESP_LOGE(kTag, "%s failed: %s", step, esp_err_to_name(error));
  return false;
}

}  // namespace

bool OtaTarget::begin(size_t bytes) {
  partition_ = esp_ota_get_next_update_partition(nullptr);
  if (!partition_ || bytes > partition_->size) {
    ESP_LOGE(kTag, "No space for %u bytes", static_cast<unsigned>(bytes));
    return false;
  }
  // Erases piece by piece while writing. All at once would stop the web server
  // for seconds.
  isOpen_ = succeeded("begin", esp_ota_begin(partition_, OTA_WITH_SEQUENTIAL_WRITES, &handle_));
  return isOpen_;
}

bool OtaTarget::write(const char* data, size_t size) {
  return succeeded("write", esp_ota_write(handle_, data, size));
}

bool OtaTarget::finish() {
  isOpen_ = false;  // also if it fails
  // The image for address 0 starts with the bootloader, which is intact as
  // well, but only a program has a description.
  esp_app_desc_t description{};
  if (!succeeded("check", esp_ota_end(handle_)) ||
      !succeeded("description", esp_ota_get_partition_description(partition_, &description)) ||
      !succeeded("selection", esp_ota_set_boot_partition(partition_))) {
    return false;
  }
  ESP_LOGI(kTag, "The next start uses %s", partition_->label);
  return true;
}

void OtaTarget::cancel() {
  if (isOpen_) esp_ota_abort(handle_);
  isOpen_ = false;
}

void OtaTarget::restart() { esp_restart(); }

}  // namespace uniglow

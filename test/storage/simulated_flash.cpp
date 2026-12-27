// SPDX-License-Identifier: GPL-3.0-or-later
#include "simulated_flash.h"

#include <algorithm>
#include <cstring>

#include "esp_partition.h"
#include "esp_rom_crc.h"

SimulatedFlash flash;

extern "C" {

const char* esp_err_to_name(esp_err_t) { return "error"; }

uint32_t esp_rom_crc32_le(uint32_t crc, const uint8_t* data, uint32_t size) {
  crc = ~crc;
  while (size-- > 0) {
    crc ^= *data++;
    for (int i = 0; i < 8; ++i) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320U : 0U);
  }
  return ~crc;
}

const esp_partition_t* esp_partition_find_first(int, int, const char* label) {
  static esp_partition_t partition{0, 0, "show", false, false};
  partition.size = static_cast<uint32_t>(flash.data.size());
  return partition.size > 0 && label && std::strcmp(label, "show") == 0 ? &partition : nullptr;
}

esp_err_t esp_partition_read(const esp_partition_t*, size_t offset, void* data, size_t size) {
  if (!flash.hasPower || !flash.canRead || offset + size > flash.data.size()) return ESP_FAIL;
  std::copy_n(flash.data.data() + offset, size, static_cast<uint8_t*>(data));
  return ESP_OK;
}

esp_err_t esp_partition_read_raw(const esp_partition_t* partition, size_t offset, void* data,
                                 size_t size) {
  return esp_partition_read(partition, offset, data, size);
}

esp_err_t esp_partition_write(const esp_partition_t*, size_t offset, const void* data,
                              size_t size) {
  if (!flash.hasPower || offset + size > flash.data.size()) return ESP_FAIL;
  const bool ok = flash.step();
  if (!ok) size = flash.tear ? size / 2 : 0;
  const auto* const bytes = static_cast<const uint8_t*>(data);
  for (size_t i = 0; i < size; ++i) flash.data[offset + i] &= bytes[i];
  return ok ? ESP_OK : ESP_FAIL;
}

esp_err_t esp_partition_write_raw(const esp_partition_t* partition, size_t offset, const void* data,
                                  size_t size) {
  return esp_partition_write(partition, offset, data, size);
}

esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t offset, size_t size) {
  for (size_t end = offset + size; offset < end; offset += SPI_FLASH_SEC_SIZE) {
    if (!flash.hasPower || offset + SPI_FLASH_SEC_SIZE > flash.data.size()) return ESP_FAIL;
    const bool ok = flash.step();
    ++flash.erases;
    const size_t count = ok ? SPI_FLASH_SEC_SIZE : flash.tear ? SPI_FLASH_SEC_SIZE / 2 : 0;
    std::fill_n(flash.data.begin() + static_cast<std::ptrdiff_t>(offset), count, uint8_t{0xFF});
    if (!ok) return ESP_FAIL;
  }
  return ESP_OK;
}

}  // extern "C"

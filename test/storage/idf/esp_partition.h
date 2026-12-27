// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "esp_blockdev.h"
#include "esp_err.h"

#define ESP_PARTITION_TYPE_DATA 1
#define ESP_PARTITION_SUBTYPE_DATA_NVS 2
#define ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS 4
#define SPI_FLASH_SEC_SIZE 4096

typedef struct {
  uint32_t address;
  uint32_t size;
  char label[17];
  bool encrypted;
  bool readonly;
} esp_partition_t;

#ifdef __cplusplus
extern "C" {
#endif
const esp_partition_t* esp_partition_find_first(int type, int subtype, const char* label);
esp_err_t esp_partition_read(const esp_partition_t*, size_t offset, void* data, size_t size);
esp_err_t esp_partition_read_raw(const esp_partition_t*, size_t offset, void* data, size_t size);
esp_err_t esp_partition_write(const esp_partition_t*, size_t offset, const void* data, size_t size);
esp_err_t esp_partition_write_raw(const esp_partition_t*, size_t offset, const void* data,
                                  size_t size);
esp_err_t esp_partition_erase_range(const esp_partition_t*, size_t offset, size_t size);
#ifdef __cplusplus
}
#endif

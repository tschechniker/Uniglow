// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/esp32/nvs_storage.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

#include "esp_log.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "nvs_flash.h"

namespace uniglow {

namespace {

constexpr char kTag[] = "storage";
constexpr int kVersions = 3;
constexpr size_t kPageBytes = 4096;
constexpr size_t kPageHeaderBytes = 32;

char prefixOf(StorageKind kind) {
  switch (kind) {
    case StorageKind::Fixture:
      return 'f';
    case StorageKind::Scene:
      return 's';
    case StorageKind::Settings:
      return 'c';
    case StorageKind::Live:
      return 'l';
    case StorageKind::Group:
      return 'g';
    case StorageKind::Switch:
      return 'w';
    case StorageKind::Format:
      break;
  }
  return 'v';
}

// For example "s12.0". NVS allows 15 characters.
std::string nameOf(StorageKey key) { return prefixOf(key.kind) + std::to_string(key.id) + "."; }

std::string versionOf(const std::string& name, int version) {
  return name + static_cast<char>('0' + version % kVersions);
}

bool exists(nvs_handle_t handle, const std::string& key, size_t& size) {
  size = 0;
  return nvs_get_blob(handle, key.c_str(), nullptr, &size) == ESP_OK;
}

// Finds the latest version, or returns -1. Usually there is only one. If the
// power failed before the old one was erased, there are two.
int findLatest(nvs_handle_t handle, const std::string& name) {
  bool found[kVersions];
  size_t size = 0;
  for (int i = 0; i < kVersions; ++i) found[i] = exists(handle, versionOf(name, i), size);
  for (int i = 0; i < kVersions; ++i) {
    if (found[i] && !found[(i + 1) % kVersions]) return i;
  }
  return -1;
}

bool report(const char* action, const std::string& key, esp_err_t error) {
  ESP_LOGE(kTag, "cannot %s %s: %s", action, key.c_str(), esp_err_to_name(error));
  return false;
}

bool isBlank(const uint8_t* data, size_t size) {
  return std::all_of(data, data + size, [](uint8_t value) { return value == 0xFF; });
}

// The checksum that NVS writes into the header of each page.
bool isPageHeader(const uint8_t* header) {
  uint32_t expected = 0;
  std::memcpy(&expected, header + 28, sizeof(expected));
  return expected == esp_rom_crc32_le(0xFFFFFFFFU, header + 4, 24);
}

// NVS erases what it does not understand. So look first, without writing:
// the partition must either have been used by NVS or be blank. In a blank one,
// the header of a single page may be incomplete, because the power can fail
// when NVS uses the partition for the first time.
bool isSafeToOpen(const esp_partition_t& partition) {
  std::array<uint8_t, 256> buffer;
  for (size_t page = 0; page < partition.size; page += kPageBytes) {
    if (esp_partition_read(&partition, page, buffer.data(), kPageHeaderBytes) != ESP_OK) {
      return false;
    }
    if (isPageHeader(buffer.data())) return true;
  }
  size_t startedPages = 0;
  for (size_t offset = 0; offset < partition.size; offset += buffer.size()) {
    if (esp_partition_read(&partition, offset, buffer.data(), buffer.size()) != ESP_OK) {
      return false;
    }
    size_t start = 0;
    if (offset % kPageBytes == 0) {
      start = kPageHeaderBytes;
      if (!isBlank(buffer.data(), kPageHeaderBytes)) ++startedPages;
    }
    if (startedPages > 1 || !isBlank(buffer.data() + start, buffer.size() - start)) return false;
  }
  return true;
}

}  // namespace

NvsStorage::~NvsStorage() {
  if (!isOpen_) return;
  nvs_close(documents_);
  nvs_close(quarantined_);
  nvs_flash_deinit_partition(kPartition);
}

bool NvsStorage::open() {
  const esp_partition_t* const partition =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_NVS, kPartition);
  if (!partition) {
    ESP_LOGE(kTag, "The partition table has no partition for the show");
    return false;
  }
  if (!isSafeToOpen(*partition)) {
    ESP_LOGE(kTag, "The partition for the show contains something else and stays as it is");
    return false;
  }
  // Unlike the partition for Wi-Fi, this one is never erased after an error.
  esp_err_t error = nvs_flash_init_partition(kPartition);
  if (error != ESP_OK) return report("use partition", kPartition, error);
  error = nvs_open_from_partition(kPartition, "show", NVS_READWRITE, &documents_);
  if (error == ESP_OK) {
    error = nvs_open_from_partition(kPartition, "quarantine", NVS_READWRITE, &quarantined_);
    if (error != ESP_OK) nvs_close(documents_);
  }
  if (error != ESP_OK) {
    nvs_flash_deinit_partition(kPartition);
    return report("open partition", kPartition, error);
  }
  isOpen_ = true;
  return true;
}

bool NvsStorage::contains(const std::string& key, std::string_view content) const {
  size_t size = 0;
  if (!exists(documents_, key, size) || size != content.size()) return false;
  const std::unique_ptr<char[]> stored(new (std::nothrow) char[size]);
  return stored && nvs_get_blob(documents_, key.c_str(), stored.get(), &size) == ESP_OK &&
         std::string_view(stored.get(), size) == content;
}

bool NvsStorage::eraseKey(const std::string& key) {
  const esp_err_t error = nvs_erase_key(documents_, key.c_str());
  return error == ESP_OK || error == ESP_ERR_NVS_NOT_FOUND || report("erase", key, error);
}

bool NvsStorage::write(StorageKey key, std::string_view content) {
  const std::string name = nameOf(key);
  const int latest = findLatest(documents_, name);
  if (latest >= 0 && contains(versionOf(name, latest), content)) return true;
  const std::string next = versionOf(name, latest + 1);
  // The version before the latest one may be left from a power failure. With
  // three versions, nobody could tell which one is the latest.
  if (latest >= 0 && !eraseKey(versionOf(name, latest + 2))) return false;

  esp_err_t error = nvs_set_blob(documents_, next.c_str(), content.data(), content.size());
  if (error == ESP_OK) error = nvs_commit(documents_);
  // The old version is only erased if the new one can be read.
  if (error == ESP_OK && !contains(next, content)) error = ESP_FAIL;
  if (error != ESP_OK) {
    eraseKey(next);
    return report("write", next, error);
  }
  if (latest >= 0) eraseKey(versionOf(name, latest));  // if this fails, the next write does it
  return true;
}

bool NvsStorage::remove(StorageKey key) {
  const std::string name = nameOf(key);
  const int latest = findLatest(documents_, name);
  if (latest < 0) return true;
  // The latest version goes last. Otherwise an older one could come back.
  return eraseKey(versionOf(name, latest + 1)) && eraseKey(versionOf(name, latest + 2)) &&
         eraseKey(versionOf(name, latest)) && nvs_commit(documents_) == ESP_OK;
}

ReadResult NvsStorage::read(StorageKey key, char* buffer, size_t capacity, size_t& size) {
  const std::string name = nameOf(key);
  const int latest = findLatest(documents_, name);
  if (latest < 0) return ReadResult::Missing;
  const std::string version = versionOf(name, latest);
  size = capacity;
  const esp_err_t error = nvs_get_blob(documents_, version.c_str(), buffer, &size);
  if (error == ESP_OK) return ReadResult::Ok;
  if (error == ESP_ERR_NVS_INVALID_LENGTH) return ReadResult::TooLarge;
  report("read", version, error);
  return ReadResult::Failed;
}

bool NvsStorage::list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) {
  count = 0;
  nvs_iterator_t entry = nullptr;
  esp_err_t error = nvs_entry_find_in_handle(documents_, NVS_TYPE_BLOB, &entry);
  bool fits = true;
  for (; error == ESP_OK && fits; error = nvs_entry_next(&entry)) {
    nvs_entry_info_t info;
    if (nvs_entry_info(entry, &info) != ESP_OK || info.key[0] != prefixOf(kind)) continue;
    const auto id = static_cast<uint32_t>(std::strtoul(info.key + 1, nullptr, 10));
    if (std::find(ids, ids + count, id) != ids + count) continue;  // another version
    fits = count < capacity;
    if (fits) ids[count++] = id;
  }
  nvs_release_iterator(entry);
  std::sort(ids, ids + count);
  return fits && (error == ESP_OK || error == ESP_ERR_NVS_NOT_FOUND);
}

bool NvsStorage::quarantine(StorageKey key) {
  const std::string name = nameOf(key);
  const int latest = findLatest(documents_, name);
  if (latest < 0) return false;
  const std::string version = versionOf(name, latest);

  // The keys are growing numbers.
  std::array<uint32_t, kMaxQuarantined> numbers{};
  size_t count = 0;
  uint32_t next = 1;
  nvs_iterator_t entry = nullptr;
  esp_err_t error = nvs_entry_find_in_handle(quarantined_, NVS_TYPE_BLOB, &entry);
  for (; error == ESP_OK; error = nvs_entry_next(&entry)) {
    nvs_entry_info_t info;
    if (nvs_entry_info(entry, &info) != ESP_OK) continue;
    const auto number = static_cast<uint32_t>(std::strtoul(info.key, nullptr, 10));
    next = std::max(next, number + 1);
    if (count < numbers.size()) numbers[count++] = number;
  }
  nvs_release_iterator(entry);
  if (error != ESP_ERR_NVS_NOT_FOUND) return report("set aside", version, error);
  if (count == numbers.size()) {
    const uint32_t oldest = *std::min_element(numbers.begin(), numbers.end());
    nvs_erase_key(quarantined_, std::to_string(oldest).c_str());
  }

  // Starts with the name, for whoever looks at it later.
  size_t size = 0;
  if (!exists(documents_, version, size)) return false;
  const size_t start = version.size() + 1;
  const std::unique_ptr<char[]> value(new (std::nothrow) char[start + size]);
  if (!value) return report("set aside", version, ESP_ERR_NO_MEM);
  *std::copy(version.begin(), version.end(), value.get()) = '\n';
  error = nvs_get_blob(documents_, version.c_str(), value.get() + start, &size);
  if (error == ESP_OK) {
    error = nvs_set_blob(quarantined_, std::to_string(next).c_str(), value.get(), start + size);
  }
  if (error == ESP_OK) error = nvs_commit(quarantined_);
  if (error != ESP_OK) return report("set aside", version, error);
  ESP_LOGW(kTag, "%s is damaged and was set aside", version.c_str());
  return remove(key);
}

}  // namespace uniglow

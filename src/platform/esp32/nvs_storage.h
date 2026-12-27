// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "nvs.h"
#include "uniglow/storage.h"

namespace uniglow {

// Keeps every document in the NVS partition "show", which contains nothing
// else. Never erases the partition.
//
// NVS can lose both versions of a value if the power fails while it replaces
// the value. So a new version gets a new key, and only then the old key is
// erased. Keys end with a number from 0 to 2 that counts the versions.
class NvsStorage : public Storage {
 public:
  static constexpr char kPartition[] = "show";
  // Documents that were set aside. The oldest one makes room for the next.
  static constexpr size_t kMaxQuarantined = 4;

  NvsStorage() = default;
  ~NvsStorage() override;
  NvsStorage(const NvsStorage&) = delete;
  NvsStorage& operator=(const NvsStorage&) = delete;

  // Returns false if the partition is missing or contains something else.
  bool open();

  bool write(StorageKey key, std::string_view content) override;
  bool remove(StorageKey key) override;
  ReadResult read(StorageKey key, char* buffer, size_t capacity, size_t& size) override;
  bool list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) override;
  bool quarantine(StorageKey key) override;

 private:
  bool contains(const std::string& key, std::string_view content) const;
  bool eraseKey(const std::string& key);

  nvs_handle_t documents_ = 0;
  nvs_handle_t quarantined_ = 0;
  bool isOpen_ = false;
};

}  // namespace uniglow

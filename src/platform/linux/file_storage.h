// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

#include "uniglow/storage.h"

namespace uniglow {

// Keeps every document as a JSON file in one directory. A file is written next
// to the old one and then renamed, so it is always complete.
class FileStorage : public Storage {
 public:
  FileStorage() = default;
  ~FileStorage() override;
  FileStorage(const FileStorage&) = delete;
  FileStorage& operator=(const FileStorage&) = delete;

  // Creates the directory if necessary and locks it, so that two programs
  // cannot use it at the same time.
  bool open(const std::string& directory, std::string& problem);

  bool write(StorageKey key, std::string_view content) override;
  bool remove(StorageKey key) override;
  ReadResult read(StorageKey key, char* buffer, size_t capacity, size_t& size) override;
  bool list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) override;
  bool quarantine(StorageKey key) override;

 private:
  bool syncDirectory();
  bool report(const char* action, const std::string& name) const;

  std::string path_;
  int directory_ = -1;
};

}  // namespace uniglow

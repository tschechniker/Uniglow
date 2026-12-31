// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace uniglow {

enum class StorageKind : uint8_t { Fixture, Scene, Settings, Live, Format, Group, Switch };

// Identifies a stored document. Only fixtures, scenes, groups and switches have
// an id other than 0.
struct StorageKey {
  StorageKind kind;
  uint32_t id = 0;
};

enum class ReadResult : uint8_t { Ok, Missing, TooLarge, Failed };

// Keeps small JSON documents. Implemented by each platform.
class Storage {
 public:
  virtual ~Storage() = default;

  // Replaces the document completely or, on failure, not at all. A crash or a
  // power loss at any time must leave either the old or the new content.
  virtual bool write(StorageKey key, std::string_view content) = 0;

  // Succeeds as well if the document does not exist.
  virtual bool remove(StorageKey key) = 0;

  virtual ReadResult read(StorageKey key, char* buffer, size_t capacity, size_t& size) = 0;

  // Fills in the ids of all documents of this kind in ascending order. Returns
  // false if they cannot be read or if there are more than fit.
  virtual bool list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) = 0;

  // Sets a damaged document aside, so that it is not overwritten and somebody
  // can look at it. After this, the document is missing.
  virtual bool quarantine(StorageKey key) = 0;
};

}  // namespace uniglow

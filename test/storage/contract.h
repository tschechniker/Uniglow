// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "uniglow/json.h"
#include "uniglow/storage.h"

// Stops the test program with the place of the problem.
#define CHECK(condition)                                                      \
  do {                                                                        \
    if (!(condition)) {                                                       \
      std::fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
      std::exit(1);                                                           \
    }                                                                         \
  } while (false)

inline std::string readAll(uniglow::Storage& storage, uniglow::StorageKey key) {
  std::string text(uniglow::kMaxJsonBytes, '\0');
  size_t size = 0;
  if (storage.read(key, text.data(), text.size(), size) != uniglow::ReadResult::Ok) return {};
  text.resize(size);
  return text;
}

inline std::vector<uint32_t> listAll(uniglow::Storage& storage, uniglow::StorageKind kind) {
  std::vector<uint32_t> ids(256);
  size_t count = 0;
  CHECK(storage.list(kind, ids.data(), ids.size(), count));
  ids.resize(count);
  return ids;
}

// What every implementation of Storage must do. reopen() closes the storage
// and opens it again with the same content, like a restart.
inline void testContract(const std::function<uniglow::Storage&()>& reopen) {
  using uniglow::ReadResult;
  using uniglow::StorageKey;
  using uniglow::StorageKind;
  const StorageKey scene{StorageKind::Scene, 7};
  const StorageKey settings{StorageKind::Settings};
  char buffer[8];
  size_t size = 0;

  // Nothing is there yet.
  uniglow::Storage* storage = &reopen();
  for (const StorageKind kind : {StorageKind::Fixture, StorageKind::Scene, StorageKind::Settings,
                                 StorageKind::Live, StorageKind::Group,
                                 StorageKind::Switch}) {
    CHECK(storage->read({kind, 0}, buffer, sizeof(buffer), size) == ReadResult::Missing);
  }
  CHECK(listAll(*storage, StorageKind::Scene).empty());
  CHECK(storage->remove(scene));

  // Contents survive a restart and stay apart.
  const std::string large(uniglow::kMaxJsonBytes, 'x');
  CHECK(storage->write(scene, "scene"));
  CHECK(storage->write({StorageKind::Fixture, 7}, "fixture"));
  CHECK(storage->write({StorageKind::Group, 7}, "group"));
  CHECK(storage->write({StorageKind::Switch, 7}, "switch"));
  CHECK(storage->write({StorageKind::Scene, 1000000}, large));
  CHECK(storage->write({StorageKind::Scene, 70}, ""));
  CHECK(storage->write(settings, "settings"));
  CHECK(storage->write({StorageKind::Live}, "live"));
  for (int round = 0; round < 2; ++round) {
    CHECK(readAll(*storage, scene) == "scene");
    CHECK(readAll(*storage, {StorageKind::Fixture, 7}) == "fixture");
    CHECK(readAll(*storage, {StorageKind::Group, 7}) == "group");
    CHECK(readAll(*storage, {StorageKind::Scene, 1000000}) == large);
    CHECK(storage->read({StorageKind::Scene, 70}, buffer, sizeof(buffer), size) == ReadResult::Ok);
    CHECK(size == 0);
    CHECK(readAll(*storage, settings) == "settings");
    CHECK(readAll(*storage, {StorageKind::Live}) == "live");
    CHECK((listAll(*storage, StorageKind::Scene) == std::vector<uint32_t>{7, 70, 1000000}));
    CHECK((listAll(*storage, StorageKind::Fixture) == std::vector<uint32_t>{7}));
    CHECK((listAll(*storage, StorageKind::Group) == std::vector<uint32_t>{7}));
    CHECK((listAll(*storage, StorageKind::Switch) == std::vector<uint32_t>{7}));
    CHECK(readAll(*storage, {StorageKind::Switch, 7}) == "switch");
    storage = &reopen();
  }

  // The buffer fits exactly or not.
  CHECK(storage->read(settings, buffer, 8, size) == ReadResult::Ok && size == 8);
  CHECK(storage->read(settings, buffer, 7, size) == ReadResult::TooLarge);
  uint32_t ids[3];
  CHECK(storage->list(StorageKind::Scene, ids, 3, size) && size == 3);
  CHECK(!storage->list(StorageKind::Scene, ids, 2, size));

  // Replaced often, always the latest content counts.
  for (int i = 0; i < 20; ++i) {
    const std::string content(static_cast<size_t>(i * 311 % 5000), static_cast<char>('a' + i));
    CHECK(storage->write(scene, content));
    CHECK(readAll(*storage, scene) == content);
    if (i % 7 == 0) storage = &reopen();
    CHECK(readAll(*storage, scene) == content);
  }

  CHECK(storage->remove(scene));
  CHECK(storage->read(scene, buffer, sizeof(buffer), size) == ReadResult::Missing);
  storage = &reopen();
  CHECK((listAll(*storage, StorageKind::Scene) == std::vector<uint32_t>{70, 1000000}));

  // Damaged documents make room for new ones, also repeatedly.
  for (int i = 0; i < 6; ++i) {
    CHECK(storage->write(settings, "broken " + std::to_string(i)));
    CHECK(storage->quarantine(settings));
    CHECK(storage->read(settings, buffer, sizeof(buffer), size) == ReadResult::Missing);
  }
  CHECK(storage->write(settings, "good"));
  storage = &reopen();
  CHECK(readAll(*storage, settings) == "good");
  CHECK(readAll(*storage, {StorageKind::Scene, 1000000}) == large);
}

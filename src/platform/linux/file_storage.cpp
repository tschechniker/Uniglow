// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/file_storage.h"

#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace uniglow {

namespace {

constexpr std::string_view kExtension = ".json";
constexpr size_t kMaxIdDigits = 9;

std::string_view prefixOf(StorageKind kind) {
  switch (kind) {
    case StorageKind::Fixture:
      return "fixture-";
    case StorageKind::Scene:
      return "scene-";
    case StorageKind::Settings:
      return "settings";
    case StorageKind::Live:
      return "live";
    case StorageKind::Group:
      return "group-";
    case StorageKind::Switch:
      return "switch-";
    case StorageKind::Format:
      break;
  }
  return "format";
}

std::string nameOf(StorageKey key) {
  std::string name(prefixOf(key.kind));
  if (key.kind == StorageKind::Fixture || key.kind == StorageKind::Scene ||
      key.kind == StorageKind::Group || key.kind == StorageKind::Switch) {
    name += std::to_string(key.id);
  }
  return name.append(kExtension);
}

// Returns 0 if this is not the name of a document of this kind.
uint32_t idOf(std::string_view name, StorageKind kind) {
  const std::string_view prefix = prefixOf(kind);
  if (name.size() <= prefix.size() + kExtension.size()) return 0;
  const std::string_view digits =
      name.substr(prefix.size(), name.size() - prefix.size() - kExtension.size());
  if (name.substr(0, prefix.size()) != prefix || digits.size() > kMaxIdDigits ||
      name.substr(name.size() - kExtension.size()) != kExtension || digits.front() == '0') {
    return 0;
  }
  uint32_t id = 0;
  for (const char c : digits) {
    if (c < '0' || c > '9') return 0;
    id = id * 10 + static_cast<uint32_t>(c - '0');
  }
  return id;
}

bool createDirectories(const std::string& path) {
  for (size_t end = path.find('/', 1);; end = path.find('/', end + 1)) {
    const std::string part = path.substr(0, end);
    if (::mkdir(part.c_str(), 0755) != 0 && errno != EEXIST) return false;
    if (end == std::string::npos) return true;
  }
}

bool writeAll(int fd, std::string_view content) {
  while (!content.empty()) {
    const ssize_t count = ::write(fd, content.data(), content.size());
    if (count < 0 && errno == EINTR) continue;
    if (count <= 0) return false;
    content.remove_prefix(static_cast<size_t>(count));
  }
  return true;
}

}  // namespace

FileStorage::~FileStorage() {
  if (directory_ >= 0) ::close(directory_);
}

bool FileStorage::report(const char* action, const std::string& name) const {
  std::fprintf(stderr, "uniglow: cannot %s %s/%s: %s\n", action, path_.c_str(), name.c_str(),
               std::strerror(errno));
  return false;
}

bool FileStorage::open(const std::string& directory, std::string& problem) {
  path_ = directory;
  if (createDirectories(directory)) {
    directory_ = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  }
  if (directory_ < 0) {
    problem = "cannot open the data directory " + directory + ": " + std::strerror(errno);
    return false;
  }
  if (::flock(directory_, LOCK_EX | LOCK_NB) != 0) {
    problem = "the data directory " + directory + " is already used by another Uniglow";
    return false;
  }
  return true;
}

bool FileStorage::syncDirectory() { return ::fsync(directory_) == 0; }

bool FileStorage::write(StorageKey key, std::string_view content) {
  const std::string name = nameOf(key);
  const std::string temporary = name + ".tmp";
  const int fd =
      ::openat(directory_, temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) return report("write", name);
  // The content must be on the disk before the new name refers to it.
  bool ok = writeAll(fd, content) && ::fsync(fd) == 0;
  ok = ::close(fd) == 0 && ok;
  ok = ok && ::renameat(directory_, temporary.c_str(), directory_, name.c_str()) == 0;
  if (!ok) {
    report("write", name);
    ::unlinkat(directory_, temporary.c_str(), 0);
    return false;
  }
  return syncDirectory() || report("write", name);
}

bool FileStorage::remove(StorageKey key) {
  const std::string name = nameOf(key);
  if (::unlinkat(directory_, name.c_str(), 0) != 0) {
    return errno == ENOENT || report("delete", name);
  }
  return syncDirectory() || report("delete", name);
}

ReadResult FileStorage::read(StorageKey key, char* buffer, size_t capacity, size_t& size) {
  const std::string name = nameOf(key);
  const int fd = ::openat(directory_, name.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
  if (fd < 0) {
    if (errno == ENOENT) return ReadResult::Missing;
    report("read", name);
    return ReadResult::Failed;
  }
  ReadResult result = ReadResult::Ok;
  size = 0;
  for (;;) {
    char extra = 0;  // detects files that are larger than the buffer
    const bool isFull = size == capacity;
    const ssize_t count = ::read(fd, isFull ? &extra : buffer + size, isFull ? 1 : capacity - size);
    if (count < 0 && errno == EINTR) continue;
    if (count < 0) {
      report("read", name);
      result = ReadResult::Failed;
    }
    if (count <= 0) break;
    if (isFull) {
      result = ReadResult::TooLarge;
      break;
    }
    size += static_cast<size_t>(count);
  }
  ::close(fd);
  return result;
}

bool FileStorage::list(StorageKind kind, uint32_t* ids, size_t capacity, size_t& count) {
  count = 0;
  const int fd = ::openat(directory_, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
  DIR* const entries = fd < 0 ? nullptr : ::fdopendir(fd);
  if (!entries) {
    if (fd >= 0) ::close(fd);
    return report("read", "");
  }
  bool ok = true;
  errno = 0;
  while (const dirent* entry = ::readdir(entries)) {
    const uint32_t id = idOf(entry->d_name, kind);
    if (id == 0) continue;
    if (count >= capacity) {
      ok = false;
      break;
    }
    ids[count++] = id;
  }
  if (errno != 0) ok = false;
  ::closedir(entries);
  std::sort(ids, ids + count);
  return ok;
}

bool FileStorage::quarantine(StorageKey key) {
  const std::string name = nameOf(key);
  // Keep earlier broken files as well.
  for (int number = 1; number <= 100; ++number) {
    const std::string target = name + (number == 1 ? "" : "." + std::to_string(number)) + ".broken";
    if (::faccessat(directory_, target.c_str(), F_OK, AT_SYMLINK_NOFOLLOW) == 0) continue;
    if (::renameat(directory_, name.c_str(), directory_, target.c_str()) != 0) break;
    std::fprintf(stderr, "uniglow: %s/%s is damaged, renamed to %s\n", path_.c_str(), name.c_str(),
                 target.c_str());
    return syncDirectory();
  }
  return report("rename", name);
}

}  // namespace uniglow

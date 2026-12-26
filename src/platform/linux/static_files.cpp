// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/static_files.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>

namespace uniglow {

namespace {

constexpr off_t kMaxFileBytes = 1024 * 1024;

bool isPathCharacter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
         c == '_' || c == '.' || c == '/';
}

// Allows only plain names. That excludes "..", hidden files, and all encoded
// characters, because '%' is not allowed either.
bool isPlainPath(std::string_view path) {
  return !path.empty() && path.front() == '/' && path.back() != '/' &&
         std::all_of(path.begin(), path.end(), isPathCharacter) &&
         path.find("/.") == std::string_view::npos && path.find("//") == std::string_view::npos;
}

// Returns an empty type for files that do not belong to a web interface.
std::string_view contentTypeOf(std::string_view path) {
  constexpr std::string_view kTypes[][2] = {{".html", "text/html; charset=utf-8"},
                                            {".css", "text/css; charset=utf-8"},
                                            {".js", "text/javascript; charset=utf-8"},
                                            {".svg", "image/svg+xml"}};
  for (const auto& [extension, type] : kTypes) {
    if (path.size() > extension.size() &&
        path.substr(path.size() - extension.size()) == extension) {
      return type;
    }
  }
  return {};
}

bool resolve(const std::string& path, std::string& result) {
  char* const resolved = ::realpath(path.c_str(), nullptr);
  if (!resolved) return false;
  result = resolved;
  std::free(resolved);
  return true;
}

bool readFile(const std::string& path, std::string& content) {
  const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
  if (fd < 0) return false;
  struct stat info {};
  bool ok = ::fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size <= kMaxFileBytes;
  if (ok) {
    content.resize(static_cast<size_t>(info.st_size));
    size_t size = 0;
    while (size < content.size()) {
      const ssize_t count = ::read(fd, &content[size], content.size() - size);
      if (count < 0 && errno == EINTR) continue;
      if (count < 0) ok = false;
      if (count <= 0) break;
      size += static_cast<size_t>(count);
    }
    content.resize(size);
  }
  ::close(fd);
  return ok;
}

}  // namespace

bool StaticFiles::useDirectory(const std::string& directory) {
  struct stat info {};
  if (!resolve(directory, root_)) return false;
  return ::stat(root_.c_str(), &info) == 0 && S_ISDIR(info.st_mode);
}

bool StaticFiles::find(std::string_view path, StaticFile& file) const {
  if (path == "/") path = "/index.html";
  if (root_.empty() || !isPlainPath(path)) return false;
  file.contentType = contentTypeOf(path);
  if (file.contentType.empty()) return false;

  // Links may point to other places, so check where the path really leads.
  std::string resolved;
  if (!resolve(root_ + std::string(path), resolved)) return false;
  const std::string prefix = root_ == "/" ? root_ : root_ + "/";
  if (resolved.compare(0, prefix.size(), prefix) != 0) return false;
  return readFile(resolved, file.content);
}

}  // namespace uniglow

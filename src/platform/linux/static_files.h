// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace uniglow {

struct StaticFile {
  std::string_view contentType;
  std::string content;
};

// Finds the files of the web interface.
class StaticFiles {
 public:
  // Reads files from this directory on every request, so that changes are
  // visible after reloading the page. Returns false if it does not exist.
  bool useDirectory(const std::string& directory);

  // The path is the raw path of a request. Returns false for everything that
  // is not a regular file inside the directory.
  bool find(std::string_view path, StaticFile& file) const;

 private:
  std::string root_;  // resolved, without a trailing slash
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

#include "platform/sockets/web_files.h"

namespace uniglow {

// Without a directory, these are the files that were built into the program.
class StaticFiles : public WebFiles {
 public:
  // Reads files from this directory on every request, so that changes are
  // visible after reloading the page. Returns false if it does not exist.
  bool useDirectory(const std::string& directory);

  bool find(std::string_view path, StaticFile& file) const override;

 private:
  std::string root_;  // resolved, without a trailing slash; empty: built-in files
};

}  // namespace uniglow

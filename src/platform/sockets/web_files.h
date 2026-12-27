// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace uniglow {

struct StaticFile {
  std::string_view contentType;
  std::string_view content;
  bool isCompressed = false;  // with gzip
  std::string storage;        // holds the content if it is not built in
};

// The files of the web interface that were built into the program.
class WebFiles {
 public:
  virtual ~WebFiles() = default;

  // The path is the raw path of a request. Returns false for everything that
  // is not a file of the web interface. The content is valid as long as the
  // file object stays where it is.
  virtual bool find(std::string_view path, StaticFile& file) const;

 protected:
  // Checks the path and fills in the type.
  static bool findType(std::string_view& path, StaticFile& file);
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

namespace uniglow {

// Receives a new version of the program while the old one keeps running. Used
// by the API thread, one update at a time.
class FirmwareTarget {
 public:
  virtual ~FirmwareTarget() = default;

  // Each returns false if it fails. Then cancel() follows.
  virtual bool begin(size_t bytes) = 0;
  virtual bool write(const char* data, size_t size) = 0;
  // Checks that the image is intact and selects it for the next start.
  virtual bool finish() = 0;

  // Gives up. The current version stays selected.
  virtual void cancel() = 0;
  // Starts the selected version.
  virtual void restart() = 0;
};

}  // namespace uniglow

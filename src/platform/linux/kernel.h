// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace uniglow {

// How the kernel is called to use a device. Tests replace it with simulated ones.
class Kernel {
 public:
  virtual ~Kernel() = default;
  // Like the functions of the system: -1 and errno after a problem.
  virtual int open(const std::string& path, int flags) = 0;
  virtual int control(int file, unsigned long request, void* argument) = 0;
  virtual void close(int file) = 0;
};

class LinuxKernel : public Kernel {
 public:
  int open(const std::string& path, int flags) override;
  int control(int file, unsigned long request, void* argument) override;
  void close(int file) override;
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/kernel.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace uniglow {

int LinuxKernel::open(const std::string& path, int flags) { return ::open(path.c_str(), flags); }

int LinuxKernel::control(int file, unsigned long request, void* argument) {
  return ::ioctl(file, request, argument);
}

void LinuxKernel::close(int file) { ::close(file); }

}  // namespace uniglow

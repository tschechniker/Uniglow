// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/udmx_device.h"

#include <fcntl.h>
#include <linux/usb/ch9.h>
#include <linux/usbdevice_fs.h>
#include <sys/ioctl.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace uniglow::udmx {

namespace {

constexpr uint8_t kSetChannelRange = 2;
constexpr uint32_t kTimeoutMs = 500;
constexpr unsigned kMaxNumber = 999;  // of a bus or a device, they have 3 digits

std::string readLine(const std::filesystem::path& path) {
  std::ifstream file(path);
  std::string line;
  std::getline(file, line);
  return line;
}

bool readNumber(const std::filesystem::path& path, unsigned& number) {
  std::ifstream file(path);
  return file >> number && number <= kMaxNumber;
}

bool isAdapter(const std::filesystem::path& device) {
  const std::string vendor = readLine(device / "idVendor");
  const std::string product = readLine(device / "idProduct");
  if (vendor == "03eb" && product == "8888") return true;  // a clone, the D512 by AVLdiy
  // Many different devices share these numbers, for example programmers for
  // microcontrollers. Only the name tells them apart.
  return vendor == "16c0" && product == "05dc" && readLine(device / "product") == "uDMX";
}

Problem problemOf(int error) {
  switch (error) {
    case ENODEV:
    case ENOENT:
    case ENXIO:
    case ESHUTDOWN:
      return Problem::Gone;
    case EACCES:
    case EPERM:
      return Problem::Denied;
    case EBUSY:
      return Problem::Busy;
    default:
      return Problem::Failed;
  }
}

}  // namespace

std::string findAdapter(const UsbPaths& paths) {
  std::string found;
  std::error_code error;
  std::filesystem::directory_iterator device(paths.descriptions, error);
  for (; !error && device != std::filesystem::directory_iterator(); device.increment(error)) {
    unsigned bus = 0;
    unsigned number = 0;
    if (!isAdapter(device->path()) || !readNumber(device->path() / "busnum", bus) ||
        !readNumber(device->path() / "devnum", number)) {
      continue;
    }
    char name[16];
    std::snprintf(name, sizeof(name), "/%03u/%03u", bus, number);
    const std::string path = paths.devices + name;
    // The order of a directory is random.
    if (found.empty() || path < found) found = path;
  }
  return found;
}

Problem Adapter::open(const std::string& path) {
  close();
  file_ = kernel_.open(path, O_RDWR | O_CLOEXEC);
  if (file_ < 0) return problemOf(errno);
  // Keeps other lighting programs away. They would send at the same time.
  unsigned interface = 0;
  if (kernel_.control(file_, USBDEVFS_CLAIMINTERFACE, &interface) < 0) {
    const Problem problem = problemOf(errno);
    close();
    return problem;
  }
  return Problem::None;
}

void Adapter::close() {
  if (file_ >= 0) kernel_.close(file_);
  file_ = -1;
}

Problem Adapter::send(const Universe& universe, size_t channelCount) {
  if (!isOpen()) return Problem::Gone;
  std::array<uint8_t, kUniverseSize> data;  // the kernel takes no constant data
  const size_t size = std::min(channelCount, data.size());
  std::copy_n(universe.data(), size, data.begin());
  usbdevfs_ctrltransfer transfer{};
  transfer.bRequestType = USB_DIR_OUT | USB_TYPE_VENDOR | USB_RECIP_INTERFACE;
  transfer.bRequest = kSetChannelRange;
  transfer.wValue = static_cast<uint16_t>(size);
  transfer.wIndex = 0;  // the first channel
  transfer.wLength = static_cast<uint16_t>(size);
  transfer.timeout = kTimeoutMs;
  transfer.data = data.data();
  const int sent = kernel_.control(file_, USBDEVFS_CONTROL, &transfer);
  if (sent < 0) return problemOf(errno);
  return static_cast<size_t>(sent) == size ? Problem::None : Problem::Failed;
}

}  // namespace uniglow::udmx

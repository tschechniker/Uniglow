// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "platform/linux/kernel.h"
#include "uniglow/dmx.h"

// The USB adapter uDMX by anyma and its clones, used through the Linux kernel without libusb.
// It creates the DMX signal itself and repeats the last values it has received.
namespace uniglow::udmx {

// Where the kernel describes the USB devices, and where their files are.
struct UsbPaths {
  std::string descriptions = "/sys/bus/usb/devices";
  std::string devices = "/dev/bus/usb";
};

// Returns the file of the first adapter, or nothing if none is connected.
std::string findAdapter(const UsbPaths& paths);

enum class Problem : uint8_t {
  None,
  Gone,    // not connected any more
  Denied,  // this user must not use it
  Busy,    // another program uses it
  Failed,
};

// Sends to one adapter until it is closed.
class Adapter {
 public:
  explicit Adapter(Kernel& kernel) : kernel_(kernel) {}
  ~Adapter() { close(); }
  Adapter(const Adapter&) = delete;
  Adapter& operator=(const Adapter&) = delete;

  Problem open(const std::string& path);
  void close();
  bool isOpen() const { return file_ >= 0; }

  // Sends the first channels, the adapter keeps the others. Waits until it has
  // them, at most half a second. Always use the same number while the lights stay
  // the same: an adapter crashed after many short transfers of different lengths.
  Problem send(const Universe& universe, size_t channelCount = kUniverseSize);

 private:
  Kernel& kernel_;
  int file_ = -1;
};

}  // namespace uniglow::udmx

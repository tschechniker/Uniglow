// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace uniglow {

// The own Wi-Fi network of the device, encrypted with WPA2. Uniglow never
// connects to another network.
class AccessPoint {
 public:
  static constexpr char kAddress[] = "192.168.4.1";
  static constexpr uint8_t kMaxStations = 4;

  // Returns false if the network could not be started.
  bool start();

 private:
  bool configureAddress();
  bool configureRadio();
};

}  // namespace uniglow

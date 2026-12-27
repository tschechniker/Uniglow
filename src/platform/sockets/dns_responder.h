// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>

namespace uniglow {

// Makes http://uniglow/ work in the network of the access point.
class DnsResponder {
 public:
  DnsResponder() = default;
  ~DnsResponder();
  DnsResponder(const DnsResponder&) = delete;
  DnsResponder& operator=(const DnsResponder&) = delete;

  // Only listens on this IPv4 address, which is also the answer.
  bool open(const char* address, uint16_t port);

  int socket() const { return socket_; }

  // Answers waiting queries without blocking. Call when the socket is readable.
  void answerQueries() const;

 private:
  int socket_ = -1;
  std::array<uint8_t, 4> address_{};
};

}  // namespace uniglow

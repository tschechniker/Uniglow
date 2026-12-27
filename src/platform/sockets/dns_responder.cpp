// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/sockets/dns_responder.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>

#include "uniglow/dns.h"

namespace uniglow {

namespace {

constexpr int kQueriesPerCall = 8;  // the web server also needs time

}  // namespace

DnsResponder::~DnsResponder() {
  if (socket_ >= 0) ::close(socket_);
}

bool DnsResponder::open(const char* address, uint16_t port) {
  sockaddr_in name{};
  name.sin_family = AF_INET;
  name.sin_port = htons(port);
  if (::inet_pton(AF_INET, address, &name.sin_addr) != 1) return false;
  static_assert(sizeof(name.sin_addr) == sizeof(address_));
  std::memcpy(address_.data(), &name.sin_addr, sizeof(address_));
  socket_ = ::socket(AF_INET, SOCK_DGRAM, 0);
  return socket_ >= 0 && ::fcntl(socket_, F_SETFL, O_NONBLOCK) == 0 &&
         ::bind(socket_, reinterpret_cast<const sockaddr*>(&name), sizeof(name)) == 0;
}

void DnsResponder::answerQueries() const {
  for (int i = 0; i < kQueriesPerCall; ++i) {
    // One byte more than allowed, to notice packets that are too long.
    std::array<uint8_t, kMaxDnsBytes + 1> query;
    std::array<uint8_t, kMaxDnsBytes + 16> answer;
    sockaddr_in sender{};
    socklen_t senderSize = sizeof(sender);
    const ssize_t size = ::recvfrom(socket_, query.data(), query.size(), 0,
                                    reinterpret_cast<sockaddr*>(&sender), &senderSize);
    if (size < 0) return;
    const size_t answerSize = answerDnsQuery(query.data(), static_cast<size_t>(size), "uniglow",
                                             address_, answer.data(), answer.size());
    if (answerSize == 0) continue;
    // Best effort: whoever gets no answer asks again.
    static_cast<void>(::sendto(socket_, answer.data(), answerSize, 0,
                               reinterpret_cast<const sockaddr*>(&sender), senderSize));
  }
}

}  // namespace uniglow

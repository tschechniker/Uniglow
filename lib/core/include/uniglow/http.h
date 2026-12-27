// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace uniglow {

constexpr size_t kMaxHttpHeadBytes = 8 * 1024;
constexpr size_t kMaxHttpHeaders = 64;

enum class HttpMethod : uint8_t { Get, Head, Post, Put, Patch, Delete };

// The request line and the headers that Uniglow uses. All views point into the
// parsed buffer.
struct HttpRequest {
  HttpMethod method = HttpMethod::Get;
  std::string_view path;   // starts with '/', not decoded
  std::string_view query;  // without '?'
  std::string_view host;
  std::string_view origin;  // empty if missing
  std::string_view contentType;
  std::string_view ifNoneMatch;
  uint32_t contentLength = 0;
  bool hasOrigin = false;
  bool keepAlive = true;
};

// Returns the size of the request head including the blank line, or 0 if it is
// not complete yet. Everything before searchedBytes has been searched before.
size_t findHttpHeadEnd(std::string_view data, size_t searchedBytes);

// Parses a complete head. Returns 0 on success, otherwise the HTTP status to
// answer with. Anything ambiguous is rejected, so that a proxy in front cannot
// see a different request.
uint16_t parseHttpHead(std::string_view head, HttpRequest& request);

// True if the content type is JSON, with or without parameters.
bool isJsonContentType(std::string_view contentType);

const char* httpReason(uint16_t status);

// Decides which names the server answers to. This stops foreign websites from
// reaching Uniglow through the browser of a user (DNS rebinding, CSRF).
class HostPolicy {
 public:
  static constexpr size_t kMaxHosts = 8;
  static constexpr size_t kMaxHostBytes = 253;

  // Allows localhost, 127.0.0.1 and [::1], unless withLocalhost is false.
  explicit HostPolicy(uint16_t port, bool withLocalhost = true)
      : port_(port), localhost_(withLocalhost) {}

  // Allows another name, without port. Returns false if it is not a valid host
  // name or the list is full.
  bool allow(std::string_view host);

  // Allows all IPv4 addresses. A foreign website always has a name instead.
  void allowAnyIpv4() { anyIpv4_ = true; }

  // Checks the Host header and, if present, that Origin is the same site.
  bool accepts(const HttpRequest& request) const;

 private:
  bool acceptsHost(std::string_view hostAndPort) const;

  struct Host {
    std::array<char, kMaxHostBytes> text{};
    uint8_t size = 0;
    std::string_view view() const { return {text.data(), size}; }
  };
  std::array<Host, kMaxHosts> hosts_{};
  size_t count_ = 0;
  uint16_t port_;
  bool localhost_;
  bool anyIpv4_ = false;
};

// True for addresses such as 192.168.1.20.
bool isIpv4Address(std::string_view text);

}  // namespace uniglow

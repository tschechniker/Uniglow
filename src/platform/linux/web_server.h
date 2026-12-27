// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <csignal>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "platform/linux/static_files.h"
#include "platform/linux/steady_clock.h"
#include "uniglow/api.h"
#include "uniglow/http.h"

namespace uniglow {

// A small HTTP/1.1 server for the web interface. One thread serves all
// connections with non-blocking sockets. This thread is the API thread of the
// controller.
class WebServer {
 public:
  WebServer(Controller& controller, const StaticFiles& files);
  ~WebServer();
  WebServer(const WebServer&) = delete;
  WebServer& operator=(const WebServer&) = delete;

  // Returns false and explains the problem if the port cannot be used.
  bool open(const std::string& address, uint16_t port, std::string& problem);
  uint16_t port() const { return port_; }

  // Must be set before run().
  void setHostPolicy(const HostPolicy& policy) { hosts_ = policy; }

  // Serves requests until stop is set by a signal handler.
  void run(const volatile std::sig_atomic_t& stop);

 private:
  struct Connection;
  enum class Mode : uint8_t {
    Request,    // reads requests and writes responses
    Events,     // sends live events until the browser leaves
    DmxEvents,  // the same with channel values
    Draining,   // the response is out, waits for the other side to close
    Closed,
  };

  void acceptConnections(uint32_t now);
  void readFrom(Connection& connection, uint32_t now);
  void writeTo(Connection& connection, uint32_t now);
  void processRequests(Connection& connection, uint32_t now);
  void answer(Connection& connection, uint32_t now);
  void startEvents(Connection& connection, Mode mode, uint32_t now);
  void sendEvents(uint32_t now);
  void respond(Connection& connection, uint16_t status, std::string_view contentType,
               std::string_view body,
               bool isCompressed = false);
  void respondError(Connection& connection, uint16_t status, std::string_view code);
  size_t eventConnections() const;

  Controller& controller_;
  const StaticFiles& files_;
  Api api_;
  HostPolicy hosts_{0};
  SteadyClock clock_;
  int listener_ = -1;
  uint16_t port_ = 0;
  uint32_t acceptAgainAt_ = 0;
  bool acceptPaused_ = false;
  std::vector<std::unique_ptr<Connection>> connections_;
  std::vector<char> eventBuffer_;
  uint32_t eventRound_ = 0;
};

}  // namespace uniglow

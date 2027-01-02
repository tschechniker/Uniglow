// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <csignal>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "platform/sockets/dns_responder.h"
#include "platform/sockets/web_files.h"
#include "uniglow/api.h"
#include "uniglow/engine.h"
#include "uniglow/firmware.h"
#include "uniglow/http.h"

namespace uniglow {

// How much memory and how many sockets the server may use.
struct ServerLimits {
  size_t connections = 32;
  size_t eventConnections = 16;
  // Limits the request head, at most kMaxHttpHeadBytes.
  size_t headBytes = kMaxHttpHeadBytes;
  // Shared buffers for long requests and answers. Requests that need one wait
  // until it is free.
  size_t largeBuffers = 32;
  // If all connections are in use: close an idle one or let new ones wait,
  // instead of rejecting them.
  bool waitWhenFull = false;
};

// A small HTTP/1.1 server for the web interface. One thread serves all
// connections with non-blocking sockets. This thread is the API thread of the
// controller. Runs with every implementation of POSIX sockets, also lwIP.
class WebServer {
 public:
  WebServer(Controller& controller, const WebFiles& files, const Clock& clock,
            const ServerLimits& limits = {});
  ~WebServer();
  WebServer(const WebServer&) = delete;
  WebServer& operator=(const WebServer&) = delete;

  // Returns false and explains the problem if the port cannot be used.
  bool open(const std::string& address, uint16_t port, std::string& problem);
  uint16_t port() const { return port_; }

  // Must be set before run().
  void setHostPolicy(const HostPolicy& policy) { hosts_ = policy; }

  // Also answers DNS queries in run(), which saves a thread.
  void setDns(const DnsResponder* dns) { dns_ = dns; }

  // Accepts new firmware at /api/firmware. Without a target, there are no updates.
  void setFirmwareTarget(FirmwareTarget& target) {
    firmware_ = &target;
    api_.setUpdatable();
  }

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

  void serve(Connection& connection, short events, uint32_t now);
  void removeClosed();
  bool canAccept(uint32_t now) const;
  void acceptConnections(uint32_t now);
  Connection* longestIdle(uint32_t now) const;

  void readFrom(Connection& connection, uint32_t now);
  void writeTo(Connection& connection, uint32_t now);
  void keepUnsent(Connection& connection);
  void processRequests(Connection& connection, uint32_t now);
  bool receiveBody(Connection& connection, uint32_t now, std::string_view& body);
  bool takeLargeBuffer(Connection& connection, uint32_t now);
  void returnLargeBuffer(Connection& connection);

  void startUpload(Connection& connection, uint32_t now);
  void receiveUpload(Connection& connection, std::string_view data, uint32_t now);
  void restartIfDue(uint32_t now);

  void answer(Connection& connection, std::string_view body, uint32_t now);
  void startEvents(Connection& connection, Mode mode, uint32_t now);
  void sendEvents(uint32_t now);
  void respond(Connection& connection, uint16_t status, std::string_view contentType,
               std::string_view body, bool isCompressed = false);
  void respondJson(Connection& connection, const ApiResponse& response);
  void respondError(Connection& connection, uint16_t status, std::string_view code, uint32_t now);
  size_t eventConnections() const;

  Controller& controller_;
  const WebFiles& files_;
  const Clock& clock_;
  const ServerLimits limits_;
  Api api_;
  HostPolicy hosts_{0};
  const DnsResponder* dns_ = nullptr;
  FirmwareTarget* firmware_ = nullptr;
  enum class Update : uint8_t { None, Receiving, Restarting } update_ = Update::None;
  uint32_t restartAt_ = 0;
  int listener_ = -1;
  uint16_t port_ = 0;
  uint32_t acceptAgainAt_ = 0;
  bool acceptPaused_ = false;
  std::vector<std::unique_ptr<Connection>> connections_;
  std::vector<std::unique_ptr<char[]>> largeBuffers_;  // the free ones
  std::unique_ptr<char[]> eventBuffer_;
  uint32_t eventRound_ = 0;
};

}  // namespace uniglow

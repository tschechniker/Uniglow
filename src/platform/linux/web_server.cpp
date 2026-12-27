// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/web_server.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace uniglow {

namespace {

constexpr size_t kMaxConnections = 32;
constexpr size_t kMaxEventConnections = 16;
constexpr size_t kMaxRequestBytes = kMaxHttpHeadBytes + kMaxJsonBytes;
constexpr size_t kMaxEventBytes = 16 * 1024;

constexpr uint32_t kIdleTimeoutMs = 15000;
constexpr uint32_t kHeadTimeoutMs = 5000;
constexpr uint32_t kBodyTimeoutMs = 10000;
constexpr uint32_t kWriteTimeoutMs = 10000;
constexpr uint32_t kDrainTimeoutMs = 1000;
constexpr uint32_t kEventIntervalMs = 50;
constexpr uint32_t kIdleWakeUpMs = 250;
constexpr uint32_t kEventsPerDmxEvent = 2;

// A slow browser should get fewer frames, not old ones.
constexpr int kEventSendBuffer = 32 * 1024;

constexpr std::string_view kSecurityHeaders =
    "X-Content-Type-Options: nosniff\r\n"
    "Referrer-Policy: no-referrer\r\n"
    "Cross-Origin-Resource-Policy: same-origin\r\n"
    "Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; "
    "img-src 'self'; connect-src 'self'; base-uri 'none'; form-action 'none'; "
    "frame-ancestors 'none'\r\n";

// Correct across the overflow of the clock.
bool isDue(uint32_t now, uint32_t time) { return static_cast<int32_t>(now - time) >= 0; }

bool wouldBlock() { return errno == EAGAIN || errno == EWOULDBLOCK; }

}  // namespace

struct WebServer::Connection {
  explicit Connection(int socket) : fd(socket) { input.reserve(kMaxRequestBytes); }
  ~Connection() { ::close(fd); }
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;

  bool isWriting() const { return written < output.size(); }
  bool hasEvents() const { return mode == Mode::Events || mode == Mode::DmxEvents; }

  const int fd;
  Mode mode = Mode::Request;
  uint32_t deadline = 0;

  // Never grows beyond its capacity, so the views in request stay valid.
  std::string input;
  size_t searched = 0;
  size_t headSize = 0;  // 0 until the head is complete
  HttpRequest request;

  std::string output;
  size_t written = 0;
  bool closeAfterWrite = false;

  uint32_t sentRevision = 0;
};

WebServer::WebServer(Controller& controller, const StaticFiles& files)
    : controller_(controller), files_(files), api_(controller), eventBuffer_(kMaxEventBytes) {}

WebServer::~WebServer() {
  if (listener_ >= 0) ::close(listener_);
}

bool WebServer::open(const std::string& address, uint16_t port, std::string& problem) {
  sockaddr_in name{};
  name.sin_family = AF_INET;
  name.sin_port = htons(port);
  if (::inet_pton(AF_INET, address.c_str(), &name.sin_addr) != 1) {
    problem = "invalid address " + address;
    return false;
  }
  listener_ = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  const int on = 1;
  socklen_t size = sizeof(name);
  if (listener_ < 0 ||
      ::setsockopt(listener_, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on)) != 0 ||
      ::bind(listener_, reinterpret_cast<const sockaddr*>(&name), sizeof(name)) != 0 ||
      ::listen(listener_, 16) != 0 ||
      ::getsockname(listener_, reinterpret_cast<sockaddr*>(&name), &size) != 0) {
    problem = "cannot listen on " + address + ":" + std::to_string(port) + ": " +
              std::strerror(errno);
    return false;
  }
  port_ = ntohs(name.sin_port);
  return true;
}

void WebServer::run(const volatile std::sig_atomic_t& stop) {
  std::vector<pollfd> polled;
  uint32_t nextEvents = clock_.nowMs();
  while (!stop) {
    polled.clear();
    const uint32_t start = clock_.nowMs();
    if (acceptPaused_ && isDue(start, acceptAgainAt_)) acceptPaused_ = false;
    polled.push_back({listener_, static_cast<short>(acceptPaused_ ? 0 : POLLIN), 0});
    for (const auto& connection : connections_) {
      const bool reads = connection->mode != Mode::Request || !connection->isWriting();
      const int events = (reads ? POLLIN : 0) | (connection->isWriting() ? POLLOUT : 0);
      polled.push_back({connection->fd, static_cast<short>(events), 0});
    }

    uint32_t timeout = kIdleWakeUpMs;
    if (eventConnections() > 0) {
      timeout = isDue(start, nextEvents) ? 0 : std::min(timeout, nextEvents - start);
    }
    if (::poll(polled.data(), polled.size(), static_cast<int>(timeout)) < 0) {
      if (errno != EINTR) return;
      continue;
    }

    const uint32_t now = clock_.nowMs();
    for (size_t i = 0; i < connections_.size(); ++i) {
      Connection& connection = *connections_[i];
      const short events = polled[i + 1].revents;
      if (events & POLLOUT) {
        writeTo(connection, now);
        processRequests(connection, now);  // may have arrived while writing
      }
      if (events & POLLIN) readFrom(connection, now);
      if (events & (POLLERR | POLLNVAL)) connection.mode = Mode::Closed;
      if ((events & POLLHUP) && !(events & POLLIN)) connection.mode = Mode::Closed;
      const bool canTimeOut = !connection.hasEvents() || connection.isWriting();
      if (canTimeOut && isDue(now, connection.deadline)) {
        connection.mode = Mode::Closed;
      }
    }
    controller_.saveLiveState(now);
    if (isDue(now, nextEvents)) {
      sendEvents(now);
      nextEvents = now + kEventIntervalMs;
    }
    connections_.erase(std::remove_if(connections_.begin(), connections_.end(),
                                      [](const auto& connection) {
                                        return connection->mode == Mode::Closed;
                                      }),
                       connections_.end());
    if (polled[0].revents & POLLIN) acceptConnections(now);
  }
}

size_t WebServer::eventConnections() const {
  return static_cast<size_t>(
      std::count_if(connections_.begin(), connections_.end(),
                    [](const auto& connection) { return connection->hasEvents(); }));
}

void WebServer::acceptConnections(uint32_t now) {
  for (;;) {
    const int fd = ::accept4(listener_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
    if (fd < 0) {
      if (errno == EINTR || errno == ECONNABORTED) continue;
      if (!wouldBlock()) {  // for example no free file descriptors
        acceptPaused_ = true;
        acceptAgainAt_ = now + kIdleWakeUpMs;
      }
      return;
    }
    if (connections_.size() >= kMaxConnections) {
      constexpr std::string_view kBusy =
          "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      // Best effort. A new socket has enough space for this.
      static_cast<void>(::send(fd, kBusy.data(), kBusy.size(), MSG_NOSIGNAL));
      ::close(fd);
      continue;
    }
    const int on = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    connections_.push_back(std::make_unique<Connection>(fd));
    connections_.back()->deadline = now + kIdleTimeoutMs;
  }
}

void WebServer::readFrom(Connection& connection, uint32_t now) {
  char buffer[4096];
  const bool keepsData = connection.mode == Mode::Request;
  const size_t space = keepsData ? kMaxRequestBytes - connection.input.size() : sizeof(buffer);
  const ssize_t count = ::recv(connection.fd, buffer, std::min(space, sizeof(buffer)), 0);
  if (count < 0 && (wouldBlock() || errno == EINTR)) return;
  if (count <= 0) {
    connection.mode = Mode::Closed;
    return;
  }
  if (!keepsData) return;  // nothing more is expected
  if (connection.input.empty()) connection.deadline = now + kHeadTimeoutMs;
  connection.input.append(buffer, static_cast<size_t>(count));
  processRequests(connection, now);
}

void WebServer::processRequests(Connection& connection, uint32_t now) {
  while (connection.mode == Mode::Request && !connection.isWriting() &&
         !connection.input.empty()) {
    const std::string_view input = connection.input;
    if (connection.headSize == 0) {
      const size_t size = findHttpHeadEnd(input, connection.searched);
      connection.searched = input.size();
      if (size == 0) {
        if (input.size() >= kMaxHttpHeadBytes) respondError(connection, 431, "too_large");
        return;
      }
      const uint16_t status = parseHttpHead(input.substr(0, size), connection.request);
      if (status != 0) return respondError(connection, status, "invalid_request");
      if (!hosts_.accepts(connection.request)) {
        return respondError(connection, 403, "forbidden_host");
      }
      if (connection.request.contentLength > kMaxJsonBytes) {
        return respondError(connection, 413, "too_large");
      }
      connection.headSize = size;
      connection.deadline = now + kBodyTimeoutMs;
    }
    const size_t requestSize = connection.headSize + connection.request.contentLength;
    if (input.size() < requestSize) return;
    connection.closeAfterWrite = !connection.request.keepAlive;
    answer(connection, now);

    connection.request = HttpRequest();
    connection.input.erase(0, requestSize);
    connection.headSize = 0;
    connection.searched = 0;
    writeTo(connection, now);
  }
}

void WebServer::answer(Connection& connection, uint32_t now) {
  const HttpRequest& request = connection.request;
  if (Api::handlesPath(request.path)) {
    if (request.method == HttpMethod::Get) {
      if (request.path == "/api/events") {
        return startEvents(connection, Mode::Events, now);
      }
      if (request.path == "/api/events/dmx") {
        return startEvents(connection, Mode::DmxEvents, now);
      }
    }
    const std::string_view body =
        std::string_view(connection.input).substr(connection.headSize, request.contentLength);
    const ApiResponse response = api_.handle(request, body);
    return respond(connection, response.status, "application/json", response.body);
  }
  if (request.method != HttpMethod::Get && request.method != HttpMethod::Head) {
    const ApiResponse response = api_.error(405, "method_not_allowed");
    return respond(connection, response.status, "application/json", response.body);
  }
  StaticFile file;
  if (files_.find(request.path, file)) {
    return respond(connection, 200, file.contentType, file.content, file.isCompressed);
  }
  respond(connection, 404, "text/plain; charset=utf-8", "Not found\n");
}

void WebServer::respond(Connection& connection, uint16_t status, std::string_view contentType,
                        std::string_view body, bool isCompressed) {
  std::string& output = connection.output;
  output = "HTTP/1.1 " + std::to_string(status) + " " + httpReason(status) + "\r\n";
  output.append("Content-Type: ").append(contentType).append("\r\n");
  // Every browser understands gzip, so there is no uncompressed version.
  if (isCompressed) output += "Content-Encoding: gzip\r\n";
  output += "Content-Length: " + std::to_string(body.size()) + "\r\n";
  output.append("Cache-Control: no-store\r\n").append(kSecurityHeaders);
  if (connection.closeAfterWrite) output += "Connection: close\r\n";
  output += "\r\n";
  if (connection.request.method != HttpMethod::Head) output.append(body);
  connection.written = 0;
}

// For requests that cannot be understood or must not be answered. The rest of
// the input has no known meaning, so the connection ends.
void WebServer::respondError(Connection& connection, uint16_t status, std::string_view code) {
  connection.closeAfterWrite = true;
  connection.request = HttpRequest();
  respond(connection, status, "application/json", api_.error(status, code).body);
  connection.input.clear();
  writeTo(connection, clock_.nowMs());
}

void WebServer::writeTo(Connection& connection, uint32_t now) {
  if (!connection.isWriting()) return;
  const ssize_t count =
      ::send(connection.fd, connection.output.data() + connection.written,
             connection.output.size() - connection.written, MSG_NOSIGNAL);
  if (count < 0) {
    if (!wouldBlock() && errno != EINTR) {
      connection.mode = Mode::Closed;
    } else if (connection.written == 0) {
      connection.deadline = now + kWriteTimeoutMs;
    }
    return;
  }
  connection.written += static_cast<size_t>(count);
  connection.deadline = now + kWriteTimeoutMs;
  if (connection.isWriting()) return;

  connection.output.clear();
  connection.written = 0;
  if (connection.mode != Mode::Request) return;
  if (connection.closeAfterWrite) {
    // Closing with unread input would reset the connection, and the browser
    // could lose the response.
    ::shutdown(connection.fd, SHUT_WR);
    connection.mode = Mode::Draining;
    connection.deadline = now + kDrainTimeoutMs;
  } else {
    connection.deadline = now + (connection.input.empty() ? kIdleTimeoutMs : kHeadTimeoutMs);
  }
}

void WebServer::startEvents(Connection& connection, Mode mode, uint32_t now) {
  if (eventConnections() >= kMaxEventConnections) {
    const ApiResponse response = api_.error(503, "too_many_connections");
    return respond(connection, response.status, "application/json", response.body);
  }
  connection.mode = mode;
  connection.sentRevision = 0;
  ::setsockopt(connection.fd, SOL_SOCKET, SO_SNDBUF, &kEventSendBuffer, sizeof(kEventSendBuffer));
  connection.output =
      "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
      "Connection: close\r\n";
  connection.output.append(kSecurityHeaders).append("\r\n");
  connection.written = 0;
  connection.deadline = now + kWriteTimeoutMs;
}

void WebServer::sendEvents(uint32_t now) {
  if (eventConnections() == 0) return;
  const auto append = [this](std::string& output, std::string_view name, auto write) {
    JsonWriter json(eventBuffer_.data(), eventBuffer_.size());
    write(json);
    if (!json.ok()) return;
    output.append("event: ").append(name).append("\ndata: ").append(json.text()).append("\n\n");
  };
  std::string state;
  std::string frame;
  std::string dmx;
  const bool isDmxDue = ++eventRound_ % kEventsPerDmxEvent == 0;
  const uint32_t revision = controller_.live().revisions.any;
  append(state, "state", [this](JsonWriter& json) { api_.writeState(json); });
  append(frame, "frame", [this](JsonWriter& json) { api_.writeFrame(json); });
  if (isDmxDue) append(dmx, "dmx", [this](JsonWriter& json) { api_.writeDmx(json); });

  for (const auto& connection : connections_) {
    if (!connection->hasEvents()) continue;
    // Whoever has not received the last events yet skips these.
    if (connection->isWriting()) continue;
    if (connection->mode == Mode::DmxEvents) {
      connection->output += dmx;
      writeTo(*connection, now);
      continue;
    }
    if (connection->sentRevision != revision) connection->output += state;
    connection->sentRevision = revision;
    connection->output += frame;
    writeTo(*connection, now);
  }
}

}  // namespace uniglow

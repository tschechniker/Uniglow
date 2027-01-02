// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/sockets/web_server.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/poll.h>  // ESP-IDF has no poll.h
#include <sys/socket.h>
#include <sys/uio.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>

namespace uniglow {

namespace {

constexpr size_t kLargeBufferBytes = std::max(kMaxJsonBytes, Api::kMaxResponseBytes);
constexpr size_t kEventBufferBytes = 16 * 1024;  // state, frame and channels of a full show
constexpr size_t kMaxResponseHeadBytes = 1024;

constexpr uint32_t kIdleTimeoutMs = 15000;
constexpr uint32_t kHeadTimeoutMs = 5000;
constexpr uint32_t kBodyTimeoutMs = 10000;
constexpr uint32_t kWriteTimeoutMs = 10000;
constexpr uint32_t kLargeBufferTimeoutMs = 20000;  // in total, however fast data arrives
constexpr uint32_t kDrainTimeoutMs = 1000;
constexpr uint32_t kRestartDelayMs = 1000;  // the browser receives the answer before
constexpr uint32_t kMinIdleMs = 1000;  // before a connection makes room for another one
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

#ifdef __linux__
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;  // lwIP has no signals and refuses the flag
#endif

// Correct across the overflow of the clock.
bool isDue(uint32_t now, uint32_t time) { return static_cast<int32_t>(now - time) >= 0; }

// lwIP reports ENOMEM while its buffers are in use.
bool isTemporary(int error) {
  return error == EAGAIN || error == EWOULDBLOCK || error == EINTR || error == ENOMEM;
}

bool makeNonBlocking(int fd) { return ::fcntl(fd, F_SETFL, O_NONBLOCK) == 0; }

// Operating the show must not wait for somebody's long upload. The answers to
// these requests are short.
bool hasShortAnswer(std::string_view path) {
  return path == "/api/state" || path == "/api/simulation" ||
         path == "/api/audio/source" || path == "/api/events" || path == "/api/events/dmx";
}

}  // namespace

struct WebServer::Connection {
  explicit Connection(int socket) : fd(socket) {}
  ~Connection() { ::close(fd); }
  Connection(const Connection&) = delete;
  Connection& operator=(const Connection&) = delete;

  bool isWriting() const { return !unsentHead.empty() || !unsentBody.empty(); }
  bool hasEvents() const { return mode == Mode::Events || mode == Mode::DmxEvents; }
  bool isIdle() const { return mode == Mode::Request && inputSize == 0 && !isWriting() && uploadRest == 0; }

  void addHead(std::string_view text) {
    const size_t size = std::min(text.size(), responseHead.size() - unsentHead.size());
    text.copy(responseHead.data() + unsentHead.size(), size);
    unsentHead = {responseHead.data(), unsentHead.size() + size};
  }

  const int fd;
  Mode mode = Mode::Request;
  uint32_t deadline = 0;

  // The request head, short bodies and whatever arrives after them.
  std::unique_ptr<char[]> input;
  size_t inputSize = 0;
  size_t searched = 0;
  size_t headSize = 0;  // 0 until the head is complete
  HttpRequest request;

  // Holds a body that is too long for the input, and later a long answer.
  std::unique_ptr<char[]> large;
  size_t largeSize = 0;
  uint32_t largeDeadline = 0;
  bool isReceivingLarge = false;
  bool waitsForLarge = false;

  // New firmware is written at once and never kept.
  size_t uploadRest = 0;  // bytes that are still missing
  const char* uploadError = nullptr;
  uint16_t uploadStatus = 200;

  std::array<char, kMaxResponseHeadBytes> responseHead;
  std::string_view unsentHead;
  std::string_view unsentBody;
  bool isBodyTemporary = false;     // the body must be copied before the next request
  std::unique_ptr<char[]> keptBody;  // such a copy
  StaticFile file;
  bool closeAfterWrite = false;

  uint32_t sentRevision = 0;
};

WebServer::WebServer(Controller& controller, const WebFiles& files, const Clock& clock,
                     const ServerLimits& limits)
    : controller_(controller), files_(files), clock_(clock), limits_(limits), api_(controller) {}

WebServer::~WebServer() {
  if (listener_ >= 0) ::close(listener_);
}

bool WebServer::open(const std::string& address, uint16_t port, std::string& problem) {
  // Everything large is allocated now, so that it cannot fail later.
  connections_.reserve(limits_.connections);
  largeBuffers_.reserve(limits_.largeBuffers);
  eventBuffer_.reset(new (std::nothrow) char[kEventBufferBytes]);
  bool hasMemory = eventBuffer_ != nullptr;
  for (size_t i = 0; i < limits_.largeBuffers; ++i) {
    largeBuffers_.emplace_back(new (std::nothrow) char[kLargeBufferBytes]);
    hasMemory = hasMemory && largeBuffers_.back() != nullptr;
  }
  if (!hasMemory) {
    problem = "not enough memory";
    return false;
  }

  sockaddr_in name{};
  name.sin_family = AF_INET;
  name.sin_port = htons(port);
  if (::inet_pton(AF_INET, address.c_str(), &name.sin_addr) != 1) {
    problem = "invalid address " + address;
    return false;
  }
  listener_ = ::socket(AF_INET, SOCK_STREAM, 0);
  const int on = 1;
  socklen_t size = sizeof(name);
  if (listener_ < 0 || !makeNonBlocking(listener_) ||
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
  polled.reserve(limits_.connections + 2);
  uint32_t nextEvents = clock_.nowMs();
  while (!stop) {
    polled.clear();
    const uint32_t start = clock_.nowMs();
    if (acceptPaused_ && isDue(start, acceptAgainAt_)) acceptPaused_ = false;
    polled.push_back({listener_, static_cast<short>(canAccept(start) ? POLLIN : 0), 0});
    for (const auto& connection : connections_) {
      const bool reads = connection->mode != Mode::Request ||
                         (!connection->isWriting() && !connection->waitsForLarge);
      const int events = (reads ? POLLIN : 0) | (connection->isWriting() ? POLLOUT : 0);
      polled.push_back({connection->fd, static_cast<short>(events), 0});
    }
    if (dns_) polled.push_back({dns_->socket(), POLLIN, 0});

    uint32_t timeout = kIdleWakeUpMs;
    if (eventConnections() > 0) {
      timeout = isDue(start, nextEvents) ? 0 : std::min(timeout, nextEvents - start);
    }
    if (::poll(polled.data(), static_cast<nfds_t>(polled.size()), static_cast<int>(timeout)) < 0) {
      if (errno != EINTR) return;
      continue;
    }

    if (dns_ && polled.back().revents != 0) dns_->answerQueries();
    const uint32_t now = clock_.nowMs();
    for (size_t i = 0; i < connections_.size(); ++i) {
      serve(*connections_[i], polled[i + 1].revents, now);
    }
    controller_.saveLiveState(now);
    restartIfDue(now);
    if (isDue(now, nextEvents)) {
      sendEvents(now);
      nextEvents = now + kEventIntervalMs;
    }
    removeClosed();
    for (const auto& connection : connections_) {
      if (connection->waitsForLarge && !largeBuffers_.empty()) processRequests(*connection, now);
    }
    if (polled[0].revents & POLLIN) acceptConnections(now);
  }
}

void WebServer::serve(Connection& connection, short events, uint32_t now) {
  if (events & POLLOUT) {
    writeTo(connection, now);
    processRequests(connection, now);  // may have arrived while writing
  }
  if (events & POLLIN) readFrom(connection, now);
  if (events & (POLLERR | POLLNVAL)) connection.mode = Mode::Closed;
  if ((events & POLLHUP) && !(events & POLLIN)) connection.mode = Mode::Closed;
  const bool canTimeOut = !connection.hasEvents() || connection.isWriting();
  if (canTimeOut && isDue(now, connection.deadline)) connection.mode = Mode::Closed;
  if (connection.large && isDue(now, connection.largeDeadline)) connection.mode = Mode::Closed;
}

void WebServer::removeClosed() {
  for (const auto& connection : connections_) {
    if (connection->mode != Mode::Closed) continue;
    returnLargeBuffer(*connection);
    if (connection->uploadRest > 0 && !connection->uploadError) {
      firmware_->cancel();
      update_ = Update::None;
    }
  }
  connections_.erase(
      std::remove_if(connections_.begin(), connections_.end(),
                     [](const auto& connection) { return connection->mode == Mode::Closed; }),
      connections_.end());
}

size_t WebServer::eventConnections() const {
  return static_cast<size_t>(
      std::count_if(connections_.begin(), connections_.end(),
                    [](const auto& connection) { return connection->hasEvents(); }));
}

// --- New connections ---

WebServer::Connection* WebServer::longestIdle(uint32_t now) const {
  Connection* result = nullptr;
  for (const auto& connection : connections_) {
    // The deadline of an idle connection tells since when it is idle.
    if (!connection->isIdle()) continue;
    if (!isDue(now + kIdleTimeoutMs, connection->deadline + kMinIdleMs)) continue;
    if (!result || isDue(result->deadline, connection->deadline)) result = connection.get();
  }
  return result;
}

bool WebServer::canAccept(uint32_t now) const {
  if (acceptPaused_) return false;
  return !limits_.waitWhenFull || connections_.size() < limits_.connections || longestIdle(now);
}

void WebServer::acceptConnections(uint32_t now) {
  while (canAccept(now)) {
    if (limits_.waitWhenFull && connections_.size() >= limits_.connections) {
      longestIdle(now)->mode = Mode::Closed;
      removeClosed();
    }
    const int fd = ::accept(listener_, nullptr, nullptr);
    if (fd < 0) {
      if (errno == EINTR || errno == ECONNABORTED) continue;
      if (errno != EAGAIN && errno != EWOULDBLOCK) {  // for example no free sockets
        acceptPaused_ = true;
        acceptAgainAt_ = now + kIdleWakeUpMs;
      }
      return;
    }
    if (connections_.size() >= limits_.connections) {
      constexpr std::string_view kBusy =
          "HTTP/1.1 503 Service Unavailable\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
      // Best effort. A new socket has enough space for this.
      static_cast<void>(::send(fd, kBusy.data(), kBusy.size(), kSendFlags));
      ::close(fd);
      continue;
    }
    std::unique_ptr<Connection> connection(new (std::nothrow) Connection(fd));
    if (!connection) {
      ::close(fd);
      return;
    }
    connection->input.reset(new (std::nothrow) char[limits_.headBytes]);
    if (!connection->input || !makeNonBlocking(fd)) return;
    const int on = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &on, sizeof(on));
    connection->deadline = now + kIdleTimeoutMs;
    connections_.push_back(std::move(connection));
  }
}

// --- Requests ---

void WebServer::readFrom(Connection& connection, uint32_t now) {
  if (connection.mode == Mode::Closed) return;
  char ignored[256];
  char* target = ignored;
  size_t space = sizeof(ignored);
  const bool keepsData = connection.mode == Mode::Request;
  if (keepsData && connection.isReceivingLarge) {
    target = connection.large.get() + connection.largeSize;
    space = connection.request.contentLength - connection.largeSize;
  } else if (keepsData && connection.uploadRest > 0) {
    target = connection.input.get();
    space = std::min(limits_.headBytes, connection.uploadRest);
  } else if (keepsData) {
    target = connection.input.get() + connection.inputSize;
    space = limits_.headBytes - connection.inputSize;
  }
  if (space == 0) return;
  const ssize_t count = ::recv(connection.fd, target, space, 0);
  if (count < 0 && isTemporary(errno)) return;
  if (count <= 0) {
    connection.mode = Mode::Closed;
    return;
  }
  if (!keepsData) return;  // nothing more is expected
  if (connection.uploadRest > 0) {
    return receiveUpload(connection, {target, static_cast<size_t>(count)}, now);
  }
  if (connection.isReceivingLarge) {
    connection.largeSize += static_cast<size_t>(count);
  } else {
    if (connection.inputSize == 0) connection.deadline = now + kHeadTimeoutMs;
    connection.inputSize += static_cast<size_t>(count);
  }
  processRequests(connection, now);
}

void WebServer::processRequests(Connection& connection, uint32_t now) {
  while (connection.mode == Mode::Request && !connection.isWriting() && connection.inputSize > 0) {
    const std::string_view input(connection.input.get(), connection.inputSize);
    HttpRequest& request = connection.request;
    if (connection.headSize == 0) {
      const size_t size = findHttpHeadEnd(input, connection.searched);
      connection.searched = input.size();
      if (size == 0) {
        if (input.size() >= limits_.headBytes) respondError(connection, 431, "too_large", now);
        return;
      }
      const uint16_t status = parseHttpHead(input.substr(0, size), request);
      if (status != 0) return respondError(connection, status, "invalid_request", now);
      if (!hosts_.accepts(request)) return respondError(connection, 403, "forbidden_host", now);
      if (firmware_ && request.path == "/api/firmware") {
        connection.headSize = size;
        return startUpload(connection, now);
      }
      if (request.contentLength > kMaxJsonBytes) {
        return respondError(connection, 413, "too_large", now);
      }
      connection.headSize = size;
      connection.deadline = now + kBodyTimeoutMs;
    }
    std::string_view body;
    if (!receiveBody(connection, now, body)) return;
    connection.closeAfterWrite = !request.keepAlive;
    answer(connection, body, now);

    // The body is either in the large buffer or behind the head.
    const size_t used =
        connection.headSize + (connection.isReceivingLarge ? 0 : request.contentLength);
    connection.inputSize -= used;
    std::memmove(connection.input.get(), connection.input.get() + used, connection.inputSize);
    connection.isReceivingLarge = false;
    connection.request = HttpRequest();
    connection.headSize = 0;
    connection.searched = 0;
    writeTo(connection, now);
  }
}

// --- New firmware ---

void WebServer::startUpload(Connection& connection, uint32_t now) {
  const HttpRequest& request = connection.request;
  if (request.method != HttpMethod::Post) {
    return respondError(connection, 405, "method_not_allowed", now);
  }
  // Websites cannot send this type without asking first.
  if (request.contentType != "application/octet-stream") {
    return respondError(connection, 415, "content_type", now);
  }
  if (request.contentLength == 0) return respondError(connection, 400, "invalid_value", now);

  connection.uploadRest = request.contentLength;
  if (update_ != Update::None) {
    connection.uploadStatus = 409;
    connection.uploadError = "update_running";
  } else if (firmware_->begin(request.contentLength)) {
    update_ = Update::Receiving;
  } else {
    firmware_->cancel();
    connection.uploadStatus = 500;
    connection.uploadError = "update_failed";
  }
  // The request points into the input, which receives the firmware from now on.
  const size_t headSize = connection.headSize;
  const size_t size = std::min(connection.inputSize - headSize, connection.uploadRest);
  connection.request = HttpRequest();
  connection.headSize = connection.inputSize = connection.searched = 0;
  connection.deadline = now + kBodyTimeoutMs;
  if (size > 0) receiveUpload(connection, {connection.input.get() + headSize, size}, now);
}

// After a problem, the rest is still received. Otherwise, the browser would
// report a lost connection instead of the answer.
void WebServer::receiveUpload(Connection& connection, std::string_view data, uint32_t now) {
  connection.deadline = now + kBodyTimeoutMs;
  connection.uploadRest -= data.size();
  if (!connection.uploadError) {
    const bool isLast = connection.uploadRest == 0;
    if (!firmware_->write(data.data(), data.size()) || (isLast && !firmware_->finish())) {
      firmware_->cancel();
      update_ = Update::None;
      connection.uploadStatus = 500;
      connection.uploadError = "update_failed";
    } else if (isLast) {
      update_ = Update::Restarting;
      restartAt_ = clock_.nowMs() + kRestartDelayMs;  // the check took a while
    }
  }
  if (connection.uploadRest > 0) return;
  if (connection.uploadError) {
    return respondError(connection, connection.uploadStatus, connection.uploadError, now);
  }
  connection.closeAfterWrite = true;
  respondJson(connection, {200, "{}"});
  writeTo(connection, now);
}

void WebServer::restartIfDue(uint32_t now) {
  if (update_ != Update::Restarting || !isDue(now, restartAt_)) return;
  update_ = Update::None;
  controller_.saveLiveState(now, true);
  firmware_->restart();
}

// Returns true as soon as the body is complete and there is memory to answer.
bool WebServer::receiveBody(Connection& connection, uint32_t now, std::string_view& body) {
  const HttpRequest& request = connection.request;
  if (connection.headSize + request.contentLength > limits_.headBytes) {
    if (!connection.isReceivingLarge) {
      if (!takeLargeBuffer(connection, now)) return false;
      // Everything after the head belongs to this body.
      connection.largeSize = connection.inputSize - connection.headSize;
      std::memcpy(connection.large.get(), connection.input.get() + connection.headSize,
                  connection.largeSize);
      connection.inputSize = connection.headSize;
      connection.isReceivingLarge = true;
    }
    body = {connection.large.get(), connection.largeSize};
    return connection.largeSize == request.contentLength;
  }
  if (connection.inputSize < connection.headSize + request.contentLength) return false;
  body = {connection.input.get() + connection.headSize, request.contentLength};
  return !Api::handlesPath(request.path) || hasShortAnswer(request.path) ||
         takeLargeBuffer(connection, now);
}

bool WebServer::takeLargeBuffer(Connection& connection, uint32_t now) {
  if (connection.large) return true;
  connection.waitsForLarge = largeBuffers_.empty();
  if (connection.waitsForLarge) return false;
  connection.large = std::move(largeBuffers_.back());
  largeBuffers_.pop_back();
  connection.largeDeadline = now + kLargeBufferTimeoutMs;
  return true;
}

void WebServer::returnLargeBuffer(Connection& connection) {
  if (connection.large) largeBuffers_.push_back(std::move(connection.large));
}

void WebServer::answer(Connection& connection, std::string_view body, uint32_t now) {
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
    return respondJson(connection, api_.handle(request, body));
  }
  if (request.method != HttpMethod::Get && request.method != HttpMethod::Head) {
    return respondJson(connection, api_.error(405, "method_not_allowed"));
  }
  if (files_.find(request.path, connection.file)) {
    const StaticFile& file = connection.file;
    return respond(connection, 200, file.contentType, file.content, file.isCompressed);
  }
  respond(connection, 404, "text/plain; charset=utf-8", "Not found\n");
}

// --- Responses ---

void WebServer::respond(Connection& connection, uint16_t status, std::string_view contentType,
                        std::string_view body, bool isCompressed) {
  char line[96];
  connection.unsentHead = {};
  std::snprintf(line, sizeof(line), "HTTP/1.1 %u %s\r\nContent-Length: %u\r\nContent-Type: ",
                static_cast<unsigned>(status), httpReason(status),
                static_cast<unsigned>(body.size()));
  connection.addHead(line);
  connection.addHead(contentType);
  // Every browser understands gzip, so there is no uncompressed version.
  if (isCompressed) connection.addHead("\r\nContent-Encoding: gzip");
  connection.addHead("\r\nCache-Control: no-store\r\n");
  connection.addHead(kSecurityHeaders);
  if (connection.closeAfterWrite) connection.addHead("Connection: close\r\n");
  connection.addHead("\r\n");
  connection.unsentBody =
      connection.request.method != HttpMethod::Head ? body : std::string_view();
  connection.isBodyTemporary = false;
}

void WebServer::respondJson(Connection& connection, const ApiResponse& response) {
  respond(connection, response.status, "application/json", response.body);
  connection.isBodyTemporary = true;
}

// For requests that cannot be understood or must not be answered. The rest of
// the input has no known meaning, so the connection ends.
void WebServer::respondError(Connection& connection, uint16_t status, std::string_view code,
                             uint32_t now) {
  connection.closeAfterWrite = true;
  connection.request = HttpRequest();
  respondJson(connection, api_.error(status, code));
  connection.inputSize = 0;
  writeTo(connection, now);
}

void WebServer::writeTo(Connection& connection, uint32_t now) {
  if (!connection.isWriting() || connection.mode == Mode::Closed) return;
  std::array<iovec, 2> parts{};
  size_t partCount = 0;
  for (const std::string_view part : {connection.unsentHead, connection.unsentBody}) {
    if (!part.empty()) parts[partCount++] = {const_cast<char*>(part.data()), part.size()};
  }
  msghdr message{};
  message.msg_iov = parts.data();
  message.msg_iovlen = static_cast<decltype(message.msg_iovlen)>(partCount);
  const ssize_t count = ::sendmsg(connection.fd, &message, kSendFlags);
  if (count < 0) {
    if (!isTemporary(errno)) {
      connection.mode = Mode::Closed;
    } else if (connection.isBodyTemporary) {  // the first attempt
      connection.deadline = now + kWriteTimeoutMs;
      keepUnsent(connection);
    }
    return;
  }
  const size_t sent = static_cast<size_t>(count);
  const size_t sentHead = std::min(sent, connection.unsentHead.size());
  connection.unsentHead.remove_prefix(sentHead);
  connection.unsentBody.remove_prefix(sent - sentHead);
  connection.deadline = now + kWriteTimeoutMs;
  if (connection.isWriting()) return keepUnsent(connection);

  connection.unsentHead = connection.unsentBody = {};
  connection.isBodyTemporary = false;
  connection.keptBody.reset();
  returnLargeBuffer(connection);
  if (connection.mode != Mode::Request) return;
  if (connection.closeAfterWrite) {
    // Closing with unread input would reset the connection, and the browser
    // could lose the response.
    ::shutdown(connection.fd, SHUT_WR);
    connection.mode = Mode::Draining;
    connection.deadline = now + kDrainTimeoutMs;
  } else {
    connection.deadline = now + (connection.inputSize == 0 ? kIdleTimeoutMs : kHeadTimeoutMs);
  }
}

// Copies the rest of a body whose memory will be used for something else.
void WebServer::keepUnsent(Connection& connection) {
  if (!connection.isBodyTemporary) return;
  connection.isBodyTemporary = false;
  const std::string_view body = connection.unsentBody;
  if (body.empty()) return;
  char* target = connection.large.get();
  if (!target) {
    connection.keptBody.reset(new (std::nothrow) char[body.size()]);
    target = connection.keptBody.get();
  }
  if (!target) {
    connection.mode = Mode::Closed;
    return;
  }
  std::memcpy(target, body.data(), body.size());
  connection.unsentBody = {target, body.size()};
}

// --- Live events ---

void WebServer::startEvents(Connection& connection, Mode mode, uint32_t now) {
  if (eventConnections() >= limits_.eventConnections) {
    return respondJson(connection, api_.error(503, "too_many_connections"));
  }
  connection.mode = mode;
  connection.sentRevision = 0;
  ::setsockopt(connection.fd, SOL_SOCKET, SO_SNDBUF, &kEventSendBuffer, sizeof(kEventSendBuffer));
  connection.unsentHead = connection.unsentBody = {};
  connection.addHead(
      "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\n"
      "Connection: close\r\n");
  connection.addHead(kSecurityHeaders);
  connection.addHead("\r\n");
  connection.deadline = now + kWriteTimeoutMs;
}

void WebServer::sendEvents(uint32_t now) {
  if (eventConnections() == 0) return;
  // All events are written once, one after the other, and sent from there.
  size_t used = 0;
  const auto add = [&](std::string_view name, auto write) {
    char* const start = eventBuffer_.get() + used;
    const size_t capacity = kEventBufferBytes - used;
    const int prefix = std::snprintf(start, capacity, "event: %.*s\ndata: ",
                                     static_cast<int>(name.size()), name.data());
    const size_t offset = static_cast<size_t>(prefix);
    constexpr std::string_view kEnd = "\n\n";
    if (offset + kEnd.size() >= capacity) return std::string_view();
    JsonWriter json(start + offset, capacity - offset - kEnd.size());
    write(json);
    if (!json.ok()) return std::string_view();
    const size_t size = offset + json.text().size();
    kEnd.copy(start + size, kEnd.size());
    used += size + kEnd.size();
    return std::string_view(start, size + kEnd.size());
  };
  const bool isDmxDue = ++eventRound_ % kEventsPerDmxEvent == 0;
  const uint32_t revision = controller_.live().revisions.any;
  const std::string_view state = add("state", [this](JsonWriter& json) { api_.writeState(json); });
  const std::string_view frame = add("frame", [this](JsonWriter& json) { api_.writeFrame(json); });
  const std::string_view both(eventBuffer_.get(), state.size() + frame.size());
  std::string_view dmx;
  if (isDmxDue) dmx = add("dmx", [this](JsonWriter& json) { api_.writeDmx(json); });

  for (const auto& connection : connections_) {
    if (!connection->hasEvents()) continue;
    // Whoever has not received the last events yet skips these.
    if (connection->isWriting()) continue;
    if (connection->mode == Mode::DmxEvents) {
      connection->unsentBody = dmx;
    } else {
      connection->unsentBody = connection->sentRevision != revision ? both : frame;
      connection->sentRevision = revision;
    }
    connection->isBodyTemporary = connection->isWriting();
    writeTo(*connection, now);
  }
}

}  // namespace uniglow

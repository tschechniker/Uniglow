// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/pulse_sources.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "platform/linux/steady_clock.h"

namespace uniglow {

namespace {

constexpr uint32_t kRetryMs = 2000;
constexpr uint32_t kAnswerMs = 5000;
// Servers send nothing while an output is unused.
constexpr uint32_t kNoSamplesMs = 300;
constexpr size_t kReadBytes = 64 * 1024;

constexpr uint32_t kAuthTag = 1;
constexpr uint32_t kNameTag = 2;
constexpr uint32_t kSubscribeTag = 3;
constexpr uint32_t kFirstFreeTag = 4;

uint32_t nowMs() { return SteadyClock().nowMs(); }

// Correct across the overflow of the clock.
bool isDue(uint32_t now, uint32_t time) { return static_cast<int32_t>(now - time) >= 0; }

// Follows the rules of PulseAudio, but only for sockets on this computer.
// Empty if there is none.
std::string socketPath() {
  if (const char* server = std::getenv("PULSE_SERVER"); server && server[0] != '\0') {
    std::string path = server;
    if (path.compare(0, 5, "unix:") == 0) path.erase(0, 5);
    return path[0] == '/' ? path : std::string();
  }
  const char* const runtime = std::getenv("XDG_RUNTIME_DIR");
  const std::string directory =
      runtime && runtime[0] == '/' ? runtime : "/run/user/" + std::to_string(::getuid());
  return directory + "/pulse/native";
}

bool contains(const std::vector<AudioSource>& sources, std::string_view id) {
  return std::any_of(sources.begin(), sources.end(),
                     [id](const AudioSource& source) { return source.id.view() == id; });
}

}  // namespace

PulseSources::PulseSources()
    : wake_(::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)), thread_([this] { run(); }) {}

PulseSources::~PulseSources() {
  stop_ = true;
  ::eventfd_write(wake_, 1);
  thread_.join();
  if (wake_ >= 0) ::close(wake_);
}

// --- Other threads ---

bool PulseSources::get(size_t index, AudioSource& source) const {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (index >= sources_.size()) return false;
  source = sources_[index];
  return true;
}

void PulseSources::select(std::string_view id) {
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    selected_ = id;
    ++selection_;
    state_ = AudioState::Connecting;
    latch_.write({});
  }
  ::eventfd_write(wake_, 1);
}

// --- Audio thread ---

void PulseSources::setState(AudioState state) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (selection_ == followed_) state_ = state;
}

void PulseSources::setSources(bool isAvailable, std::vector<AudioSource> sources) {
  const std::lock_guard<std::mutex> lock(mutex_);
  const bool isSame =
      isAvailable == isAvailable_ &&
      std::equal(sources.begin(), sources.end(), sources_.begin(), sources_.end(),
                 [](const AudioSource& a, const AudioSource& b) {
                   return a.id.view() == b.id.view() && a.name.view() == b.name.view() &&
                          a.kind == b.kind;
                 });
  if (isSame) return;
  sources_ = std::move(sources);
  isAvailable_ = isAvailable;
  ++revision_;
}

void PulseSources::beSilent() {
  analysis_.reset();
  blockSize_ = 0;
  hasHalfSample_ = false;
  isSilent_ = true;
  latch_.write({});
}

void PulseSources::run() {
  while (!stop_) {
    const bool isConnected = connect();
    isAbsent_ = !isConnected;
    if (isConnected) serve();
    disconnect();
    if (!stop_) wait(static_cast<int>(kRetryMs), false);
  }
}

// Also ends when somebody chooses a source or stops the program.
void PulseSources::wait(int timeoutMs, bool withSocket) {
  constexpr int kWithoutWakeMs = 200;
  if (wake_ < 0) timeoutMs = kWithoutWakeMs;
  pollfd polled[2] = {{wake_, POLLIN, 0}, {withSocket ? socket_ : -1, POLLIN, 0}};
  ::poll(polled, 2, timeoutMs);
  eventfd_t ignored = 0;
  if (polled[0].revents & POLLIN) ::eventfd_read(wake_, &ignored);

  const std::lock_guard<std::mutex> lock(mutex_);
  if (followed_ == selection_) return;
  followed_ = selection_;
  wanted_ = selected_;
  isRetrying_ = false;
}

bool PulseSources::connect() {
  sockaddr_un address{};
  address.sun_family = AF_UNIX;
  const std::string path = socketPath();
  if (path.empty() || path.size() >= sizeof(address.sun_path)) return false;
  path.copy(address.sun_path, path.size());
  socket_ = ::socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
  if (socket_ < 0) return false;
  if (::connect(socket_, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0) {
    return false;
  }

  // PulseAudio recognizes the user by these credentials.
  std::string packet = pulse::authRequest(kAuthTag);
  iovec content{packet.data(), packet.size()};
  alignas(cmsghdr) char control[CMSG_SPACE(sizeof(ucred))] = {};
  msghdr message{};
  message.msg_iov = &content;
  message.msg_iovlen = 1;
  message.msg_control = control;
  message.msg_controllen = sizeof(control);
  cmsghdr* const header = CMSG_FIRSTHDR(&message);
  header->cmsg_level = SOL_SOCKET;
  header->cmsg_type = SCM_CREDENTIALS;
  header->cmsg_len = CMSG_LEN(sizeof(ucred));
  const ucred user{::getpid(), ::getuid(), ::getgid()};
  std::memcpy(CMSG_DATA(header), &user, sizeof(user));
  if (::sendmsg(socket_, &message, MSG_NOSIGNAL) != static_cast<ssize_t>(packet.size())) {
    return false;
  }
  openRequests_ = 1;
  answerDue_ = nowMs() + kAnswerMs;
  nextTag_ = kFirstFreeTag;
  return true;
}

void PulseSources::disconnect() {
  if (socket_ >= 0) ::close(socket_);
  socket_ = -1;
  inputSize_ = 0;
  openRequests_ = sourcesTag_ = recordTag_ = 0;
  isListOutdated_ = isRetrying_ = false;
  stream_ = pulse::kNone;
  beSilent();
  setSources(false, {});
  setState(AudioState::Unavailable);
}

int PulseSources::nextTimeout(uint32_t now) const {
  int32_t result = -1;
  const auto add = [&](bool isActive, uint32_t time) {
    if (!isActive) return;
    const int32_t left = std::max(static_cast<int32_t>(time - now), 0);
    result = result < 0 ? left : std::min(result, left);
  };
  add(openRequests_ > 0, answerDue_);
  add(isRetrying_, retryAt_);
  add(!isSilent_, samplesAt_ + kNoSamplesMs);
  return result;
}

// Returns when the connection is not usable any more.
void PulseSources::serve() {
  while (!stop_) {
    wait(nextTimeout(nowMs()), true);
    if (stop_ || !receive()) return;
    const uint32_t now = nowMs();
    if (openRequests_ > 0 && isDue(now, answerDue_)) return;
    if (!isSilent_ && isDue(now, samplesAt_ + kNoSamplesMs)) beSilent();
    if (isRetrying_ && isDue(now, retryAt_)) {
      isRetrying_ = false;
      if (!requestSources()) return;
    }
    if (!follow()) return;
  }
}

// Requests are tiny. If one does not fit, the server has stopped reading.
bool PulseSources::send(const std::string& packet) {
  if (::send(socket_, packet.data(), packet.size(), MSG_NOSIGNAL) !=
      static_cast<ssize_t>(packet.size())) {
    return false;
  }
  if (openRequests_++ == 0) answerDue_ = nowMs() + kAnswerMs;
  return true;
}

bool PulseSources::receive() {
  if (input_.size() < inputSize_ + kReadBytes) input_.resize(inputSize_ + kReadBytes);
  const ssize_t count = ::recv(socket_, input_.data() + inputSize_, kReadBytes, 0);
  if (count < 0) return errno == EAGAIN || errno == EINTR;
  if (count == 0) return false;
  inputSize_ += static_cast<size_t>(count);

  size_t used = 0;
  while (inputSize_ - used >= pulse::kHeaderBytes) {
    pulse::Header header;
    if (!pulse::readHeader(input_.data() + used, header)) return false;
    if (inputSize_ - used - pulse::kHeaderBytes < header.length) break;
    const uint8_t* const content = input_.data() + used + pulse::kHeaderBytes;
    used += pulse::kHeaderBytes + header.length;
    if (header.channel == pulse::kNone) {
      if (!handleCommand(content, header.length)) return false;
    } else if (header.channel == stream_) {
      handleSamples(content, header.length);
    }
  }
  std::copy(input_.begin() + static_cast<std::ptrdiff_t>(used),
            input_.begin() + static_cast<std::ptrdiff_t>(inputSize_), input_.begin());
  inputSize_ -= used;
  return true;
}

bool PulseSources::handleCommand(const uint8_t* data, size_t size) {
  pulse::Reader reader(data, size);
  const auto command = static_cast<pulse::Command>(reader.number());
  const uint32_t tag = reader.number();
  if (!reader.ok()) return false;
  switch (command) {
    case pulse::Command::Reply:
    case pulse::Command::Error:
      if (openRequests_ == 0) return false;
      if (--openRequests_ > 0) answerDue_ = nowMs() + kAnswerMs;
      return command == pulse::Command::Reply ? handleReply(tag, reader) : handleError(tag);
    case pulse::Command::RecordStreamKilled: {
      const uint32_t channel = reader.number();
      if (!reader.ok()) return false;
      if (channel != stream_) return true;
      stream_ = pulse::kNone;
      beSilent();
      retryLater(AudioState::Missing);
      return true;
    }
    case pulse::Command::SubscribeEvent: {
      const uint32_t event = reader.number();
      return reader.ok() && (!pulse::isSourceListEvent(event) || requestSources());
    }
    default:
      return true;  // nothing that matters here, for example a changed latency
  }
}

bool PulseSources::handleReply(uint32_t tag, pulse::Reader& reader) {
  if (tag == kAuthTag) return send(pulse::nameRequest(kNameTag));
  if (tag == kNameTag) return send(pulse::subscribeRequest(kSubscribeTag)) && requestSources();
  if (tag == sourcesTag_) {
    sourcesTag_ = 0;
    std::vector<AudioSource> sources;
    if (!pulse::readSources(reader, sources)) return false;
    setSources(true, std::move(sources));
    if (!isListOutdated_) return true;
    isListOutdated_ = false;
    return requestSources();
  }
  if (tag == recordTag_) {
    recordTag_ = 0;
    pulse::RecordStream stream;
    if (!pulse::readRecordStream(reader, stream)) return false;
    stream_ = stream.channel;
    beSilent();
    if (stream.source == streamSource_) return true;
    // The server has chosen another one, which nobody wants to listen to.
    if (!stopStream()) return false;
    retryLater(AudioState::Missing);
  }
  return true;
}

bool PulseSources::handleError(uint32_t tag) {
  if (tag == recordTag_) {
    recordTag_ = 0;
    retryLater(AudioState::Failed);
    return true;
  }
  // A stream may have ended before it was deleted. Everything else is needed.
  return tag >= kFirstFreeTag && tag != sourcesTag_;
}

void PulseSources::handleSamples(const uint8_t* data, size_t size) {
  samplesAt_ = nowMs();
  for (size_t i = 0; i < size; ++i) {
    if (!hasHalfSample_) {
      halfSample_ = data[i];
      hasHalfSample_ = true;
      continue;
    }
    hasHalfSample_ = false;
    block_[blockSize_++] =
        static_cast<int16_t>(static_cast<uint16_t>(data[i] << 8 | halfSample_));
    if (blockSize_ < block_.size()) continue;
    blockSize_ = 0;
    isSilent_ = false;
    const AudioFeatures& features = analysis_.process(block_.data(), block_.size());
    const std::lock_guard<std::mutex> lock(mutex_);
    if (selection_ == followed_) latch_.write(features);
  }
}

bool PulseSources::requestSources() {
  if (sourcesTag_ != 0) {
    isListOutdated_ = true;
    return true;
  }
  sourcesTag_ = nextTag_++;
  return send(pulse::sourcesRequest(sourcesTag_));
}

bool PulseSources::stopStream() {
  const uint32_t channel = std::exchange(stream_, pulse::kNone);
  beSilent();
  return send(pulse::deleteRequest(nextTag_++, channel));
}

void PulseSources::retryLater(AudioState state) {
  setState(state);
  isRetrying_ = true;
  retryAt_ = nowMs() + kRetryMs;
}

// Brings the stream in line with the choice.
bool PulseSources::follow() {
  if (!isAvailable_ || recordTag_ != 0) return true;  // continues after the answer
  // Only this thread changes the list, so it can read it without the lock.
  const bool exists = contains(sources_, wanted_);
  if (stream_ != pulse::kNone) {
    if (exists && streamSource_ == wanted_) {
      setState(AudioState::Running);
      return true;
    }
    if (!stopStream()) return false;
  }
  if (wanted_.empty() || isRetrying_) return true;
  if (!exists) {
    setState(AudioState::Missing);  // an event tells when it appears
    return true;
  }
  setState(AudioState::Connecting);
  streamSource_ = wanted_;
  recordTag_ = nextTag_++;
  return send(pulse::recordRequest(recordTag_, wanted_));
}

}  // namespace uniglow

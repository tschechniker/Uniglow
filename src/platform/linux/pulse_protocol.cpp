// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/pulse_protocol.h"

#include <algorithm>
#include <cstring>

namespace uniglow::pulse {

namespace {

constexpr uint8_t kSigned16LittleEndian = 3;
constexpr uint8_t kMonoPosition = 0;
constexpr size_t kCookieBytes = 256;
constexpr uint32_t kSourceEvents = 0x0002;
constexpr uint32_t kFragmentBytes = kSampleRate / 100 * 2;  // 10 ms
// If Uniglow is too slow, the server drops samples beyond this.
constexpr uint32_t kMaxQueuedBytes = kSampleRate / 5 * 2;
constexpr std::string_view kMonitorPrefix = "Monitor of ";

void append(std::string& bytes, uint32_t number) {
  for (int shift = 24; shift >= 0; shift -= 8) {
    bytes.push_back(static_cast<char>(number >> shift & 0xFFU));
  }
}

uint32_t readNumber(const uint8_t* bytes) {
  return static_cast<uint32_t>(bytes[0]) << 24 | static_cast<uint32_t>(bytes[1]) << 16 |
         static_cast<uint32_t>(bytes[2]) << 8 | bytes[3];
}

// Builds a packet with one command.
class Writer {
 public:
  Writer(Command command, uint32_t tag) { number(static_cast<uint32_t>(command)).number(tag); }

  Writer& number(uint32_t value) {
    bytes_ += 'L';
    append(bytes_, value);
    return *this;
  }
  Writer& flag(bool value) {
    bytes_ += value ? '1' : '0';
    return *this;
  }
  Writer& text(std::string_view value) {
    bytes_.append("t").append(value).push_back('\0');
    return *this;
  }
  Writer& data(std::string_view value) {
    bytes_ += 'x';
    append(bytes_, static_cast<uint32_t>(value.size()));
    bytes_ += value;
    return *this;
  }
  Writer& monoFormat() {
    bytes_.append("a").push_back(static_cast<char>(kSigned16LittleEndian));
    bytes_ += '\1';
    append(bytes_, kSampleRate);
    bytes_.append("m\1").push_back(static_cast<char>(kMonoPosition));
    return *this;
  }
  // Values of properties end with a zero.
  Writer& property(std::string_view name, std::string_view value) {
    text(name).number(static_cast<uint32_t>(value.size() + 1));
    return data(std::string(value) + '\0');
  }
  Writer& beginProperties() {
    bytes_ += 'P';
    return *this;
  }
  Writer& endProperties() {
    bytes_ += 'N';
    return *this;
  }

  std::string packet() const {
    std::string result;
    append(result, static_cast<uint32_t>(bytes_.size()));
    append(result, kNone);
    result.append(12, '\0');  // offset and flags, only for samples
    return result + bytes_;
  }

 private:
  std::string bytes_;
};

}  // namespace

bool readHeader(const uint8_t* bytes, Header& header) {
  header.length = readNumber(bytes);
  header.channel = readNumber(bytes + 4);
  const uint32_t flags = readNumber(bytes + 16);
  // The upper bits announce shared memory, which was not agreed on.
  return header.length <= kMaxPacketBytes && (flags & 0xFFFFFF00U) == 0;
}

// --- Reader ---

const uint8_t* Reader::take(size_t size) {
  if (failed_ || static_cast<size_t>(end_ - data_) < size) {
    failed_ = true;
    return nullptr;
  }
  const uint8_t* const result = data_;
  data_ += size;
  return result;
}

bool Reader::expect(char tag) {
  const uint8_t* const byte = take(1);
  if (byte && *byte != static_cast<uint8_t>(tag)) failed_ = true;
  return !failed_;
}

uint32_t Reader::rawNumber() {
  const uint8_t* const bytes = take(4);
  return bytes ? readNumber(bytes) : 0;
}

uint32_t Reader::number() { return expect('L') ? rawNumber() : 0; }

bool Reader::flag() {
  const uint8_t* const byte = take(1);
  if (byte && *byte != '0' && *byte != '1') failed_ = true;
  return !failed_ && *byte == '1';
}

std::string_view Reader::text() {
  const uint8_t* const tag = take(1);
  if (!tag || *tag == 'N') return {};
  const size_t left = static_cast<size_t>(end_ - data_);
  const void* const zero = left > 0 ? std::memchr(data_, 0, left) : nullptr;
  if (*tag != 't' || !zero) {
    failed_ = true;
    return {};
  }
  const auto size = static_cast<size_t>(static_cast<const uint8_t*>(zero) - data_);
  const uint8_t* const start = take(size + 1);
  return {reinterpret_cast<const char*>(start), size};
}

void Reader::skipSampleSpec() {
  if (expect('a')) take(6);
}

void Reader::skipChannelMap() {
  if (!expect('m')) return;
  if (const uint8_t* const channels = take(1)) take(*channels);
}

void Reader::skipVolume() {
  if (!expect('v')) return;
  if (const uint8_t* const channels = take(1)) take(size_t{*channels} * 4);
}

void Reader::skipTime() {
  if (expect('U')) take(8);
}

void Reader::skipProperties() {
  if (!expect('P')) return;
  while (!failed_ && !atEnd() && *data_ != 'N') {
    text();
    number();
    if (expect('x')) take(rawNumber());
  }
  expect('N');
}

// --- Answers ---

bool readSources(Reader& reader, std::vector<AudioSource>& sources) {
  sources.clear();
  while (reader.ok() && !reader.atEnd()) {
    reader.number();  // index
    const std::string_view id = reader.text();
    std::string_view name = reader.text();
    reader.skipSampleSpec();
    reader.skipChannelMap();
    reader.number();  // module
    reader.skipVolume();
    reader.flag();  // muted
    const bool isMonitor = reader.number() != kNone;
    reader.text();  // name of the monitored output
    reader.skipTime();
    reader.text();    // driver
    reader.number();  // flags
    reader.skipProperties();
    reader.skipTime();
    if (!reader.ok()) break;

    AudioSource source;
    if (isMonitor) {
      source.kind = AudioSourceKind::Playback;
      // The user interface says that it is a playback.
      if (name.size() > kMonitorPrefix.size() &&
          name.substr(0, kMonitorPrefix.size()) == kMonitorPrefix) {
        name.remove_prefix(kMonitorPrefix.size());
      }
    }
    if (!source.id.set(id) || sources.size() >= kMaxSources) continue;
    if (!source.name.set(name)) source.name = source.id;
    sources.push_back(source);
  }
  return reader.ok();
}

bool readRecordStream(Reader& reader, RecordStream& stream) {
  stream.channel = reader.number();
  reader.number();  // index of the stream on the server
  reader.number();  // longest queue
  reader.number();  // fragment
  reader.skipSampleSpec();
  reader.skipChannelMap();
  reader.number();  // index of the source
  stream.source = reader.text();
  return reader.ok() && stream.channel != kNone;
}

bool isSourceListEvent(uint32_t event) {
  constexpr uint32_t kFacilityMask = 0x0F;
  constexpr uint32_t kSource = 0x01;
  constexpr uint32_t kTypeMask = 0x30;
  constexpr uint32_t kChanged = 0x10;  // for example the volume
  return (event & kFacilityMask) == kSource && (event & kTypeMask) != kChanged;
}

// --- Requests ---

std::string authRequest(uint32_t tag) {
  // The server recognizes the user by the socket, so the cookie is empty.
  return Writer(Command::Auth, tag)
      .number(kVersion)
      .data(std::string(kCookieBytes, '\0'))
      .packet();
}

std::string nameRequest(uint32_t tag) {
  return Writer(Command::SetClientName, tag)
      .beginProperties()
      .property("application.name", "Uniglow")
      .endProperties()
      .packet();
}

std::string subscribeRequest(uint32_t tag) {
  return Writer(Command::Subscribe, tag).number(kSourceEvents).packet();
}

std::string sourcesRequest(uint32_t tag) {
  return Writer(Command::GetSourceInfoList, tag).packet();
}

std::string recordRequest(uint32_t tag, std::string_view source) {
  return Writer(Command::CreateRecordStream, tag)
      .monoFormat()
      .number(kNone)  // the source has a name instead of an index
      .text(source)
      .number(kMaxQueuedBytes)
      .flag(false)  // start at once
      .number(kFragmentBytes)
      .flag(false)  // no remap
      .flag(false)  // no remix
      .flag(false)  // fix format
      .flag(false)  // fix rate
      .flag(false)  // fix channels
      .flag(true)   // never move to another source
      .flag(false)  // variable rate
      .flag(false)  // peak detect
      .flag(true)   // adjust the latency of the source
      .beginProperties()
      .property("media.name", "Music analysis")
      .endProperties()
      .number(kNone)  // everything the source plays
      .packet();
}

std::string deleteRequest(uint32_t tag, uint32_t channel) {
  return Writer(Command::DeleteRecordStream, tag).number(channel).packet();
}

}  // namespace uniglow::pulse

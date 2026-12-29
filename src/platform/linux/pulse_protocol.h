// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "uniglow/audio.h"

// The part of the native protocol of PulseAudio that is needed to record. Also
// understood by PipeWire. All numbers are big-endian.
namespace uniglow::pulse {

// An old version on purpose: servers still support it, and its messages are
// much simpler than those of later ones.
constexpr uint32_t kVersion = 13;

constexpr size_t kHeaderBytes = 20;
constexpr size_t kMaxPacketBytes = 1024 * 1024;
constexpr size_t kMaxSources = 64;
constexpr uint32_t kNone = 0xFFFFFFFF;

constexpr uint32_t kSampleRate = 48000;

enum class Command : uint32_t {
  Error = 0,
  Reply = 2,
  CreateRecordStream = 5,
  DeleteRecordStream = 6,
  Auth = 8,
  SetClientName = 9,
  GetSourceInfoList = 24,
  Subscribe = 35,
  RecordStreamKilled = 65,
  SubscribeEvent = 66,
};

// Every packet starts with a header. Commands have the channel kNone, samples
// the one of their stream.
struct Header {
  uint32_t length = 0;
  uint32_t channel = 0;
};

// Returns false for packets that this client never agreed to receive.
bool readHeader(const uint8_t* bytes, Header& header);

// Reads the values of a command. After the first problem, everything fails.
class Reader {
 public:
  Reader(const uint8_t* data, size_t size) : data_(data), end_(data + size) {}

  bool ok() const { return !failed_; }
  bool atEnd() const { return data_ == end_; }

  uint32_t number();
  bool flag();
  std::string_view text();  // empty if there is none
  void skipSampleSpec();
  void skipChannelMap();
  void skipVolume();
  void skipTime();
  void skipProperties();

 private:
  bool expect(char tag);
  const uint8_t* take(size_t size);
  uint32_t rawNumber();

  const uint8_t* data_;
  const uint8_t* end_;
  bool failed_ = false;
};

// Reads the answer to GetSourceInfoList. Sources with unusable names are left
// out. Returns false if the answer is damaged.
bool readSources(Reader& reader, std::vector<AudioSource>& sources);

struct RecordStream {
  uint32_t channel = kNone;
  std::string_view source;  // valid as long as the packet
};

// Reads the answer to CreateRecordStream.
bool readRecordStream(Reader& reader, RecordStream& stream);

// Complete packets.
std::string authRequest(uint32_t tag);
std::string nameRequest(uint32_t tag);
std::string subscribeRequest(uint32_t tag);  // to new and removed sources
std::string sourcesRequest(uint32_t tag);
// Mono with 16 bits at kSampleRate. The server converts and mixes.
std::string recordRequest(uint32_t tag, std::string_view source);
std::string deleteRequest(uint32_t tag, uint32_t channel);

// True if a SubscribeEvent means that the list of sources has changed.
bool isSourceListEvent(uint32_t event);

}  // namespace uniglow::pulse

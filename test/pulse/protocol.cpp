// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/pulse_protocol.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace uniglow;
using namespace uniglow::pulse;

#define CHECK(condition)                                               \
  do {                                                                 \
    if (!(condition)) {                                                \
      std::printf("%s:%d: %s\n", __FILE__, __LINE__, #condition);      \
      std::exit(1);                                                    \
    }                                                                  \
  } while (false)

static std::string number(uint32_t value) {
  std::string result = "L";
  for (int shift = 24; shift >= 0; shift -= 8) result += static_cast<char>(value >> shift);
  return result;
}

static std::string text(const std::string& value) { return "t" + value + '\0'; }

static std::string format() {
  return std::string("a\x03\x02\x00\x00\xBB\x80", 7) + std::string("m\x02\x01\x02", 4);
}

static std::string source(const std::string& id, const std::string& name, uint32_t monitorOf) {
  const std::string time = "U" + std::string(8, '\0');
  return number(1) + text(id) + text(name) + format() + number(kNone) +
         std::string("v\x02", 2) + std::string(8, '\1') + "0" + number(monitorOf) +
         (monitorOf == kNone ? "N" : text("sink")) + time + text("driver") + number(0) + "P" +
         text("key") + number(2) + "x" + number(2).substr(1) + std::string("v\0", 2) + "N" + time;
}

// In a buffer of exactly this size, so that the sanitizer sees every mistake.
static bool parse(const std::string& bytes, std::vector<AudioSource>& sources) {
  const auto copy = std::make_unique<uint8_t[]>(bytes.size());
  for (size_t i = 0; i < bytes.size(); ++i) copy[i] = static_cast<uint8_t>(bytes[i]);
  Reader stream(copy.get(), bytes.size());
  RecordStream record;
  readRecordStream(stream, record);
  Reader reader(copy.get(), bytes.size());
  return readSources(reader, sources);
}

static void testSources() {
  std::vector<AudioSource> sources;
  CHECK(parse("", sources) && sources.empty());
  CHECK(parse(source("line", "Line in", kNone) + source("out.monitor", "Monitor of Speakers", 4),
              sources));
  CHECK(sources.size() == 2);
  CHECK(sources[0].id.view() == "line" && sources[0].name.view() == "Line in");
  CHECK(sources[0].kind == AudioSourceKind::Input);
  CHECK(sources[1].name.view() == "Speakers");
  CHECK(sources[1].kind == AudioSourceKind::Playback);

  // An unusable name is replaced, an unusable id cannot be chosen.
  CHECK(parse(source("a", "bad\n", kNone) + source("bad\xff", "b", kNone) +
                  source(std::string(200, 'x'), "c", kNone),
              sources));
  CHECK(sources.size() == 1 && sources[0].name.view() == "a");

  std::string many;
  for (int i = 0; i < 100; ++i) many += source("s" + std::to_string(i), "s", kNone);
  CHECK(parse(many, sources) && sources.size() == kMaxSources);
}

static void testDamagedMessages() {
  const std::string valid = source("line", "Line in", kNone);
  std::vector<AudioSource> sources;
  for (size_t size = 1; size < valid.size(); ++size) CHECK(!parse(valid.substr(0, size), sources));
  // Must not crash or read behind the end, whatever the result is.
  for (size_t i = 0; i < valid.size(); ++i) {
    for (int value = 0; value < 256; ++value) {
      std::string damaged = valid;
      damaged[i] = static_cast<char>(value);
      parse(damaged, sources);
    }
  }
}

static void testRecordStream() {
  const std::string valid = number(3) + number(9) + number(4096) + number(960) + format() +
                            number(1) + text("line") + "0";
  const auto read = [](const std::string& bytes, RecordStream& stream) {
    Reader reader(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    return readRecordStream(reader, stream);
  };
  RecordStream stream;
  CHECK(read(valid, stream) && stream.channel == 3 && stream.source == "line");
  for (size_t size = 0; size + 1 < valid.size(); ++size) {
    CHECK(!read(valid.substr(0, size), stream));
  }
  CHECK(!read(number(kNone) + valid.substr(5), stream));  // the channel of commands
}

static void testHeader() {
  uint8_t bytes[kHeaderBytes] = {0, 0, 1, 2, 0, 0, 0, 7};
  Header header;
  CHECK(readHeader(bytes, header) && header.length == 258 && header.channel == 7);
  bytes[16] = 0x80;  // shared memory
  CHECK(!readHeader(bytes, header));
  bytes[16] = 0;
  bytes[0] = 1;  // 16 MB
  CHECK(!readHeader(bytes, header));
}

static void testRequests() {
  for (const std::string& packet :
       {authRequest(1), nameRequest(2), subscribeRequest(3), sourcesRequest(4),
        recordRequest(5, "line"), deleteRequest(6, 1)}) {
    Header header;
    CHECK(readHeader(reinterpret_cast<const uint8_t*>(packet.data()), header));
    CHECK(header.length + kHeaderBytes == packet.size() && header.channel == kNone);
  }
  CHECK(isSourceListEvent(0x01) && isSourceListEvent(0x21));  // new, removed
  CHECK(!isSourceListEvent(0x11) && !isSourceListEvent(0x00));
}

int main() {
  testSources();
  testDamagedMessages();
  testRecordStream();
  testHeader();
  testRequests();
}

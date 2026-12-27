// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/dns.h"

#include <algorithm>

namespace uniglow {

namespace {

constexpr size_t kHeaderBytes = 12;
constexpr size_t kMaxNameBytes = 255;
constexpr size_t kMaxLabelBytes = 63;

constexpr uint8_t kIsAnswer = 0x80;
constexpr uint8_t kOpcodeMask = 0x78;
constexpr uint8_t kAuthoritative = 0x04;
constexpr uint8_t kTruncated = 0x02;
constexpr uint8_t kRecursionDesired = 0x01;
constexpr uint8_t kNameError = 3;

constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypeAny = 255;
constexpr uint16_t kClassInternet = 1;

uint16_t read16(const uint8_t* data) {
  return static_cast<uint16_t>((data[0] << 8) | data[1]);
}

char toLower(uint8_t c) {
  return static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
}

}  // namespace

size_t answerDnsQuery(const uint8_t* query, size_t size, std::string_view name,
                      const std::array<uint8_t, 4>& address, uint8_t* answer, size_t capacity) {
  if (size < kHeaderBytes || size > kMaxDnsBytes) return 0;
  // Exactly one question and no records in the first two sections. Additional
  // records (EDNS) are allowed and ignored.
  if ((query[2] & (kIsAnswer | kOpcodeMask | kTruncated)) != 0) return 0;
  if (read16(query + 4) != 1 || read16(query + 6) != 0 || read16(query + 8) != 0) return 0;

  // A name is a list of labels, each with its length in front, and ends with an
  // empty one. Lengths above 63 are pointers, which make no sense here.
  size_t position = kHeaderBytes;
  size_t labels = 0;
  bool matches = false;
  for (;;) {
    if (position >= size) return 0;
    const size_t length = query[position++];
    if (length == 0) break;
    if (length > kMaxLabelBytes || length > size - position) return 0;
    const uint8_t* const label = query + position;
    matches = labels == 0 && length == name.size() &&
              std::equal(label, label + length, name.begin(),
                         [](uint8_t a, char b) { return toLower(a) == b; });
    ++labels;
    position += length;
    if (position - kHeaderBytes >= kMaxNameBytes) return 0;
  }
  if (size - position < 4) return 0;
  const uint16_t type = read16(query + position);
  const uint16_t questionClass = read16(query + position + 2);
  position += 4;

  const bool hasAddress =
      matches && questionClass == kClassInternet && (type == kTypeA || type == kTypeAny);
  // Pointer to the name in the question, type A, class IN, 60 seconds, 4 bytes.
  constexpr std::array<uint8_t, 12> kRecord = {0xC0, kHeaderBytes, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4};
  const size_t total = position + (hasAddress ? kRecord.size() + address.size() : 0);
  if (total > capacity) return 0;

  std::copy(query, query + position, answer);
  answer[2] = static_cast<uint8_t>(kIsAnswer | kAuthoritative | (query[2] & kRecursionDesired));
  answer[3] = matches ? 0 : kNameError;
  std::fill(answer + 6, answer + kHeaderBytes, uint8_t{0});
  if (hasAddress) {
    answer[7] = 1;
    uint8_t* const end = std::copy(kRecord.begin(), kRecord.end(), answer + position);
    std::copy(address.begin(), address.end(), end);
  }
  return total;
}

}  // namespace uniglow

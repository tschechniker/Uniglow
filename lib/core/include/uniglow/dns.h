// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace uniglow {

constexpr size_t kMaxDnsBytes = 512;

// Answers a DNS query for one name with one IPv4 address. All other names do
// not exist, so that devices notice quickly that there is no internet. Returns
// the size of the answer, or 0 if the packet does not deserve one. The answer
// needs up to 16 bytes more than the query.
size_t answerDnsQuery(const uint8_t* query, size_t size, std::string_view name,
                      const std::array<uint8_t, 4>& address, uint8_t* answer, size_t capacity);

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace uniglow {

bool isUtf8(std::string_view text);

// Also excludes control characters.
bool isPrintableUtf8(std::string_view text);

// A short text in a fixed buffer, for scenes and fixtures.
class Name {
 public:
  static constexpr size_t kMaxBytes = 32;

  // Returns false and changes nothing if the text is empty, too long, only
  // spaces or not printable UTF-8.
  bool set(std::string_view text);

  bool isEmpty() const { return text_[0] == '\0'; }
  const char* c_str() const { return text_.data(); }
  std::string_view view() const { return text_.data(); }

 private:
  std::array<char, kMaxBytes + 1> text_{};
};

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/name.h"

#include <algorithm>
#include <cstdint>

namespace uniglow {

namespace {

bool checkUtf8(std::string_view text, bool allowControls) {
  size_t i = 0;
  while (i < text.size()) {
    const auto lead = static_cast<uint8_t>(text[i]);
    size_t length = 1;
    uint32_t code = lead;
    uint32_t smallest = 0;
    if (lead >= 0x80) {
      if (lead >= 0xC0 && lead < 0xE0) {
        length = 2;
        code = lead & 0x1FU;
        smallest = 0x80;
      } else if (lead >= 0xE0 && lead < 0xF0) {
        length = 3;
        code = lead & 0x0FU;
        smallest = 0x800;
      } else if (lead >= 0xF0 && lead < 0xF8) {
        length = 4;
        code = lead & 0x07U;
        smallest = 0x10000;
      } else {
        return false;
      }
    }
    if (length > text.size() - i) return false;
    for (size_t k = 1; k < length; ++k) {
      const auto next = static_cast<uint8_t>(text[i + k]);
      if ((next & 0xC0U) != 0x80U) return false;
      code = code << 6 | (next & 0x3FU);
    }
    if (code < smallest || code > 0x10FFFF) return false;
    if (code >= 0xD800 && code <= 0xDFFF) return false;  // surrogates
    const bool isControl = code < 0x20 || (code >= 0x7F && code < 0xA0);
    if (isControl && !allowControls) return false;
    i += length;
  }
  return true;
}

}  // namespace

bool isUtf8(std::string_view text) { return checkUtf8(text, true); }

bool isPrintableUtf8(std::string_view text) { return checkUtf8(text, false); }

bool Name::set(std::string_view text) {
  if (text.empty() || text.size() > kMaxBytes || !isPrintableUtf8(text)) return false;
  if (text.find_first_not_of(' ') == std::string_view::npos) return false;
  text_.fill('\0');
  std::copy(text.begin(), text.end(), text_.begin());
  return true;
}

}  // namespace uniglow

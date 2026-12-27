// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/json.h"

#include <charconv>
#include <cmath>
#include <limits>
#include <system_error>

#include "uniglow/name.h"

namespace uniglow {

namespace {

static_assert(kMaxJsonBytes <= std::numeric_limits<uint16_t>::max());
static_assert(kMaxJsonTokens <= std::numeric_limits<uint16_t>::max());

bool isDigit(char c) { return c >= '0' && c <= '9'; }

int hexValue(char c) {
  if (isDigit(c)) return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Reads four hex digits at the given position.
bool readHex(std::string_view text, size_t position, uint32_t& result) {
  if (position > text.size() || text.size() - position < 4) return false;
  result = 0;
  for (size_t i = 0; i < 4; ++i) {
    const int digit = hexValue(text[position + i]);
    if (digit < 0) return false;
    result = result << 4 | static_cast<uint32_t>(digit);
  }
  return true;
}

// Reads the part of a \u escape after "\u" and moves the position behind it.
bool readUnicodeEscape(std::string_view text, size_t& position, uint32_t& code) {
  if (!readHex(text, position, code)) return false;
  position += 4;
  if (code >= 0xDC00 && code <= 0xDFFF) return false;
  if (code < 0xD800 || code > 0xDBFF) return true;
  uint32_t low = 0;
  if (text.substr(position, 2) != "\\u" || !readHex(text, position + 2, low)) return false;
  if (low < 0xDC00 || low > 0xDFFF) return false;
  position += 6;
  code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
  return true;
}

char unescape(char c) {
  switch (c) {
    case '"':
    case '\\':
    case '/':
      return c;
    case 'b':
      return '\b';
    case 'f':
      return '\f';
    case 'n':
      return '\n';
    case 'r':
      return '\r';
    case 't':
      return '\t';
    default:
      return '\0';
  }
}

size_t encodeUtf8(uint32_t code, char (&bytes)[4]) {
  if (code < 0x80) {
    bytes[0] = static_cast<char>(code);
    return 1;
  }
  const auto tail = [code](unsigned shift) {
    return static_cast<char>(0x80U | ((code >> shift) & 0x3FU));
  };
  if (code < 0x800) {
    bytes[0] = static_cast<char>(0xC0U | code >> 6);
    bytes[1] = tail(0);
    return 2;
  }
  if (code < 0x10000) {
    bytes[0] = static_cast<char>(0xE0U | code >> 12);
    bytes[1] = tail(6);
    bytes[2] = tail(0);
    return 3;
  }
  bytes[0] = static_cast<char>(0xF0U | code >> 18);
  bytes[1] = tail(12);
  bytes[2] = tail(6);
  bytes[3] = tail(0);
  return 4;
}

}  // namespace

// --- JsonValue ---

bool JsonValue::is(JsonType type) const {
  return exists() && document_->tokens_[index_].type == type;
}

bool JsonValue::get(bool& result) const {
  if (!is(JsonType::Boolean)) return false;
  result = document_->source(index_) == "true";
  return true;
}

bool JsonValue::get(double& result) const {
  if (!is(JsonType::Number)) return false;
  const std::string_view text = document_->source(index_);
  double number = 0.0;
  const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
  if (error != std::errc() || end != text.data() + text.size() || !std::isfinite(number)) {
    return false;
  }
  result = number;
  return true;
}

bool JsonValue::get(uint32_t& result) const {
  double number = 0.0;
  if (!get(number) || number < 0.0 || number > 4294967295.0) return false;
  const auto whole = static_cast<uint32_t>(number);
  if (static_cast<double>(whole) != number) return false;
  result = whole;
  return true;
}

bool JsonValue::getText(char* buffer, size_t capacity, std::string_view& result) const {
  if (!is(JsonType::String)) return false;
  const std::string_view text = document_->source(index_);
  size_t size = 0;
  size_t i = 0;
  while (i < text.size()) {
    char bytes[4];
    size_t length = 1;
    if (text[i] != '\\') {
      bytes[0] = text[i++];
    } else if (text[i + 1] != 'u') {  // the parser has checked all escapes
      bytes[0] = unescape(text[i + 1]);
      i += 2;
    } else {
      i += 2;
      uint32_t code = 0;
      if (!readUnicodeEscape(text, i, code) || code == 0) return false;
      length = encodeUtf8(code, bytes);
    }
    if (length > capacity - size) return false;
    for (size_t k = 0; k < length; ++k) buffer[size++] = bytes[k];
  }
  result = {buffer, size};
  return true;
}

size_t JsonValue::size() const {
  size_t count = 0;
  for (JsonValue value = first(); value.exists(); value = value.next()) ++count;
  return count;
}

JsonValue JsonValue::operator[](std::string_view name) const {
  if (!is(JsonType::Object)) return {};
  for (JsonValue value = first(); value.exists(); value = value.next()) {
    if (value.key() == name) return value;
  }
  return {};
}

JsonValue JsonValue::first() const {
  const bool isObject = is(JsonType::Object);
  if (!isObject && !is(JsonType::Array)) return {};
  const uint16_t end = document_->tokens_[index_].next;
  const auto child = static_cast<uint16_t>(index_ + (isObject ? 2 : 1));
  return child < end ? JsonValue(document_, child, end) : JsonValue();
}

JsonValue JsonValue::next() const {
  if (!exists()) return {};
  auto following = document_->tokens_[index_].next;
  if (following >= end_) return {};
  if (document_->isKey(following)) ++following;  // continue with its value
  return JsonValue(document_, following, end_);
}

std::string_view JsonValue::key() const {
  if (!exists() || index_ == 0 || !document_->isKey(index_ - 1U)) return {};
  return document_->source(index_ - 1U);
}

// --- JsonDocument ---

JsonError JsonDocument::parse(std::string_view text) {
  valid_ = false;
  text_ = text;
  position_ = 0;
  count_ = 0;
  if (text.size() > kMaxJsonBytes) return JsonError::TooLarge;
  skipSpace();
  const JsonError error = parseValue(0);
  if (error != JsonError::None) return error;
  skipSpace();
  if (position_ != text_.size()) return JsonError::Syntax;
  valid_ = true;
  return JsonError::None;
}

JsonValue JsonDocument::root() const {
  return valid_ ? JsonValue(this, 0, static_cast<uint16_t>(count_)) : JsonValue();
}

void JsonDocument::skipSpace() {
  while (position_ < text_.size()) {
    const char c = text_[position_];
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return;
    ++position_;
  }
}

bool JsonDocument::take(char expected) {
  if (position_ >= text_.size() || text_[position_] != expected) return false;
  ++position_;
  return true;
}

bool JsonDocument::addToken(JsonType type) {
  if (count_ >= tokens_.size()) return false;
  Token& token = tokens_[count_++];
  token.start = static_cast<uint16_t>(position_);
  token.length = 0;
  token.next = static_cast<uint16_t>(count_);
  token.type = type;
  token.isKey = false;
  return true;
}

JsonError JsonDocument::parseValue(size_t depth) {
  switch (peek()) {
    case '{':
      return parseObject(depth);
    case '[':
      return parseArray(depth);
    case '"':
      return parseString();
    case 't':
      return parseWord("true", JsonType::Boolean);
    case 'f':
      return parseWord("false", JsonType::Boolean);
    case 'n':
      return parseWord("null", JsonType::Null);
    default:
      return parseNumber();
  }
}

JsonError JsonDocument::parseObject(size_t depth) {
  if (depth >= kMaxJsonDepth) return JsonError::TooDeep;
  const size_t object = count_;
  if (!addToken(JsonType::Object)) return JsonError::TooComplex;
  ++position_;
  skipSpace();
  if (!take('}')) {
    for (size_t members = 1;; ++members) {
      if (members > kMaxJsonMembers) return JsonError::TooComplex;
      const size_t key = count_;
      if (peek() != '"') return JsonError::Syntax;
      JsonError error = parseString();
      if (error != JsonError::None) return error;
      tokens_[key].isKey = true;
      if (isDuplicateKey(object, key)) return JsonError::DuplicateKey;
      skipSpace();
      if (!take(':')) return JsonError::Syntax;
      skipSpace();
      error = parseValue(depth + 1);
      if (error != JsonError::None) return error;
      skipSpace();
      if (take('}')) break;
      if (!take(',')) return JsonError::Syntax;
      skipSpace();
    }
  }
  tokens_[object].next = static_cast<uint16_t>(count_);
  return JsonError::None;
}

JsonError JsonDocument::parseArray(size_t depth) {
  if (depth >= kMaxJsonDepth) return JsonError::TooDeep;
  const size_t array = count_;
  if (!addToken(JsonType::Array)) return JsonError::TooComplex;
  ++position_;
  skipSpace();
  if (!take(']')) {
    for (;;) {
      const JsonError error = parseValue(depth + 1);
      if (error != JsonError::None) return error;
      skipSpace();
      if (take(']')) break;
      if (!take(',')) return JsonError::Syntax;
      skipSpace();
    }
  }
  tokens_[array].next = static_cast<uint16_t>(count_);
  return JsonError::None;
}

JsonError JsonDocument::parseString() {
  ++position_;
  const size_t token = count_;
  if (!addToken(JsonType::String)) return JsonError::TooComplex;
  const size_t start = position_;
  for (;;) {
    if (position_ >= text_.size()) return JsonError::Syntax;
    const char c = text_[position_];
    if (c == '"') break;
    if (static_cast<uint8_t>(c) < 0x20) return JsonError::Syntax;
    ++position_;
    if (c != '\\') continue;
    if (take('u')) {
      uint32_t code = 0;
      if (!readUnicodeEscape(text_, position_, code)) return JsonError::Syntax;
    } else if (unescape(peek()) == '\0') {
      return JsonError::Syntax;
    } else {
      ++position_;
    }
  }
  const std::string_view content = text_.substr(start, position_ - start);
  if (!isUtf8(content)) return JsonError::Syntax;
  tokens_[token].length = static_cast<uint16_t>(content.size());
  ++position_;
  return JsonError::None;
}

JsonError JsonDocument::parseNumber() {
  const size_t start = position_;
  const auto digits = [this] {
    const size_t before = position_;
    while (isDigit(peek())) ++position_;
    return position_ > before;
  };
  take('-');
  if (!take('0') && !digits()) return JsonError::Syntax;
  if (take('.') && !digits()) return JsonError::Syntax;
  if (take('e') || take('E')) {
    if (!take('+')) take('-');
    if (!digits()) return JsonError::Syntax;
  }
  const size_t end = position_;
  position_ = start;
  if (!addToken(JsonType::Number)) return JsonError::TooComplex;
  tokens_[count_ - 1].length = static_cast<uint16_t>(end - start);
  position_ = end;
  return JsonError::None;
}

JsonError JsonDocument::parseWord(std::string_view word, JsonType type) {
  if (text_.substr(position_, word.size()) != word) return JsonError::Syntax;
  if (!addToken(type)) return JsonError::TooComplex;
  tokens_[count_ - 1].length = static_cast<uint16_t>(word.size());
  position_ += word.size();
  return JsonError::None;
}

bool JsonDocument::isDuplicateKey(size_t object, size_t key) const {
  for (size_t i = object + 1; i < key; i = tokens_[i + 1].next) {
    if (source(i) == source(key)) return true;
  }
  return false;
}

// --- JsonWriter ---

void JsonWriter::append(char character) {
  if (size_ >= capacity_) {
    failed_ = true;
    return;
  }
  buffer_[size_++] = character;
}

void JsonWriter::append(std::string_view text) {
  for (const char c : text) append(c);
}

void JsonWriter::separate() {
  if (needsComma_) append(',');
  needsComma_ = true;
}

JsonWriter& JsonWriter::open(char bracket) {
  separate();
  append(bracket);
  ++depth_;
  needsComma_ = false;
  return *this;
}

JsonWriter& JsonWriter::close(char bracket) {
  if (depth_ == 0) {
    failed_ = true;
    return *this;
  }
  append(bracket);
  --depth_;
  needsComma_ = true;
  return *this;
}

void JsonWriter::appendString(std::string_view text) {
  constexpr char kHex[] = "0123456789abcdef";
  append('"');
  for (const char c : text) {
    if (c == '"' || c == '\\') {
      append('\\');
      append(c);
    } else if (static_cast<uint8_t>(c) < 0x20) {
      append("\\u00");
      append(kHex[static_cast<uint8_t>(c) >> 4]);
      append(kHex[static_cast<uint8_t>(c) & 0x0F]);
    } else {
      append(c);
    }
  }
  append('"');
}

JsonWriter& JsonWriter::key(std::string_view name) {
  separate();
  appendString(name);
  append(':');
  needsComma_ = false;
  return *this;
}

JsonWriter& JsonWriter::value(std::string_view text) {
  separate();
  appendString(text);
  return *this;
}

JsonWriter& JsonWriter::value(bool flag) {
  separate();
  append(flag ? std::string_view("true") : std::string_view("false"));
  return *this;
}

JsonWriter& JsonWriter::value(uint32_t number) {
  separate();
  char digits[12];
  const auto [end, error] = std::to_chars(digits, digits + sizeof(digits), number);
  if (error != std::errc()) failed_ = true;
  append(std::string_view(digits, static_cast<size_t>(end - digits)));
  return *this;
}

JsonWriter& JsonWriter::value(float number) {
  separate();
  if (!std::isfinite(number)) {
    failed_ = true;
    return *this;
  }
  char digits[24];
  const auto [end, error] = std::to_chars(digits, digits + sizeof(digits), number);
  if (error != std::errc()) {
    failed_ = true;
    return *this;
  }
  append(std::string_view(digits, static_cast<size_t>(end - digits)));
  return *this;
}

JsonWriter& JsonWriter::null() {
  separate();
  append("null");
  return *this;
}

}  // namespace uniglow

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace uniglow {

constexpr size_t kMaxJsonBytes = 24 * 1024;
constexpr size_t kMaxJsonDepth = 8;
constexpr size_t kMaxJsonTokens = 4096;
constexpr size_t kMaxJsonMembers = 64;  // per object

enum class JsonType : uint8_t { Null, Boolean, Number, String, Array, Object };

enum class JsonError : uint8_t { None, TooLarge, TooDeep, TooComplex, Syntax, DuplicateKey };

class JsonDocument;

// A value inside a document. Looking up something that does not exist returns
// a missing value, and all conversions of a missing value fail.
class JsonValue {
 public:
  JsonValue() = default;

  bool exists() const { return document_ != nullptr; }
  bool is(JsonType type) const;

  // Return false and leave the result unchanged if the type does not match.
  bool get(bool& result) const;
  bool get(double& result) const;    // always finite
  bool get(uint32_t& result) const;  // only whole numbers within the range

  // Copies the unescaped text. Fails if it does not fit or contains U+0000.
  bool getText(char* buffer, size_t capacity, std::string_view& result) const;

  // Number of array elements or object members.
  size_t size() const;

  JsonValue operator[](std::string_view key) const;

  // Iterates over array elements or object members:
  //   for (JsonValue v = list.first(); v.exists(); v = v.next())
  JsonValue first() const;
  JsonValue next() const;
  // Name of an object member as written in the source, including escapes. An
  // escaped name therefore never equals a known field.
  std::string_view key() const;

 private:
  friend class JsonDocument;
  JsonValue(const JsonDocument* document, uint16_t index, uint16_t end)
      : document_(document), index_(index), end_(end) {}

  const JsonDocument* document_ = nullptr;
  uint16_t index_ = 0;
  uint16_t end_ = 0;  // end of the enclosing array or object
};

// Parses JSON (RFC 8259) without allocating memory. The text is referenced and
// must outlive the document. The object takes about 32 KB.
class JsonDocument {
 public:
  JsonError parse(std::string_view text);

  // Missing if the last call to parse() failed.
  JsonValue root() const;

 private:
  friend class JsonValue;

  // Strings are stored without quotes. A key is followed by its value.
  struct Token {
    uint16_t start = 0;
    uint16_t length = 0;
    uint16_t next = 0;  // index of the token after this value
    JsonType type = JsonType::Null;
    bool isKey = false;
  };

  JsonError parseValue(size_t depth);
  JsonError parseObject(size_t depth);
  JsonError parseArray(size_t depth);
  JsonError parseString();
  JsonError parseNumber();
  JsonError parseWord(std::string_view word, JsonType type);
  bool addToken(JsonType type);
  bool isKey(size_t token) const { return tokens_[token].isKey; }
  bool isDuplicateKey(size_t object, size_t key) const;
  void skipSpace();
  bool take(char expected);
  char peek() const { return position_ < text_.size() ? text_[position_] : '\0'; }
  std::string_view source(size_t token) const {
    return text_.substr(tokens_[token].start, tokens_[token].length);
  }

  std::string_view text_;
  size_t position_ = 0;
  size_t count_ = 0;
  bool valid_ = false;
  std::array<Token, kMaxJsonTokens> tokens_{};
};

// Writes JSON into a fixed buffer. If it does not fit, ok() becomes false and
// the content must not be used.
class JsonWriter {
 public:
  JsonWriter(char* buffer, size_t capacity) : buffer_(buffer), capacity_(capacity) {}

  JsonWriter& beginObject() { return open('{'); }
  JsonWriter& endObject() { return close('}'); }
  JsonWriter& beginArray() { return open('['); }
  JsonWriter& endArray() { return close(']'); }
  JsonWriter& key(std::string_view name);

  JsonWriter& value(std::string_view text);
  JsonWriter& value(const char* text) { return value(std::string_view(text)); }
  JsonWriter& value(bool flag);
  JsonWriter& value(uint32_t number);
  JsonWriter& value(float number);  // must be finite
  JsonWriter& null();

  template <typename T>
  JsonWriter& member(std::string_view name, T content) {
    return key(name).value(content);
  }

  // True if everything fitted and all arrays and objects are closed.
  bool ok() const { return !failed_ && depth_ == 0; }
  std::string_view text() const { return {buffer_, size_}; }

 private:
  JsonWriter& open(char bracket);
  JsonWriter& close(char bracket);
  void separate();
  void append(char character);
  void append(std::string_view text);
  void appendString(std::string_view text);

  char* buffer_;
  size_t capacity_;
  size_t size_ = 0;
  size_t depth_ = 0;
  bool needsComma_ = false;
  bool failed_ = false;
};

}  // namespace uniglow

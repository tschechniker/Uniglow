// SPDX-License-Identifier: GPL-3.0-or-later
#include "uniglow/http.h"

#include <algorithm>

namespace uniglow {

namespace {

constexpr uint16_t kOk = 0;
constexpr uint16_t kBadRequest = 400;

bool isDigit(char c) { return c >= '0' && c <= '9'; }

char toLower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; }

bool equalsIgnoringCase(std::string_view a, std::string_view b) {
  return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
           return toLower(x) == toLower(y);
         });
}

// Characters allowed in header names (RFC 9110, "token").
bool isTokenCharacter(char c) {
  const char lower = toLower(c);
  return isDigit(c) || (lower >= 'a' && lower <= 'z') ||
         std::string_view("!#$%&'*+-.^_`|~").find(c) != std::string_view::npos;
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

bool parseDecimal(std::string_view text, uint32_t& result) {
  if (text.empty() || text.size() > 9 || !std::all_of(text.begin(), text.end(), isDigit)) {
    return false;
  }
  result = 0;
  for (const char c : text) result = result * 10 + static_cast<uint32_t>(c - '0');
  return true;
}

uint16_t parseMethod(std::string_view text, HttpMethod& method) {
  constexpr struct {
    std::string_view name;
    HttpMethod method;
  } kMethods[] = {{"GET", HttpMethod::Get},     {"HEAD", HttpMethod::Head},
                  {"POST", HttpMethod::Post},   {"PUT", HttpMethod::Put},
                  {"PATCH", HttpMethod::Patch}, {"DELETE", HttpMethod::Delete}};
  for (const auto& known : kMethods) {
    if (text == known.name) {
      method = known.method;
      return kOk;
    }
  }
  const bool isToken = !text.empty() && std::all_of(text.begin(), text.end(), isTokenCharacter);
  return isToken ? 501 : kBadRequest;
}

uint16_t parseRequestLine(std::string_view line, HttpRequest& request) {
  const size_t first = line.find(' ');
  if (first == std::string_view::npos) return kBadRequest;
  const size_t second = line.find(' ', first + 1);
  if (second == std::string_view::npos) return kBadRequest;

  const uint16_t status = parseMethod(line.substr(0, first), request.method);
  if (status != kOk) return status;

  const std::string_view target = line.substr(first + 1, second - first - 1);
  if (target.empty() || target.front() != '/') return kBadRequest;
  for (const char c : target) {
    if (c <= ' ' || c > '~' || c == '#') return kBadRequest;
  }
  const size_t mark = target.find('?');
  request.path = target.substr(0, mark);
  if (mark != std::string_view::npos) request.query = target.substr(mark + 1);

  const std::string_view version = line.substr(second + 1);
  if (version == "HTTP/1.1") return kOk;
  const bool looksValid = version.size() == 8 && version.substr(0, 5) == "HTTP/" &&
                          isDigit(version[5]) && version[6] == '.' && isDigit(version[7]);
  return looksValid ? 505 : kBadRequest;
}

// Headers that change the meaning of a request may appear only once.
struct SeenHeaders {
  bool host = false;
  bool contentLength = false;
  bool contentType = false;
};

uint16_t parseHeader(std::string_view line, HttpRequest& request, SeenHeaders& seen) {
  const size_t colon = line.find(':');
  if (colon == std::string_view::npos || colon == 0) return kBadRequest;
  const std::string_view name = line.substr(0, colon);
  if (!std::all_of(name.begin(), name.end(), isTokenCharacter)) return kBadRequest;
  const std::string_view value = trim(line.substr(colon + 1));
  for (const char c : value) {
    if ((static_cast<uint8_t>(c) < ' ' && c != '\t') || c == 0x7F) return kBadRequest;
  }

  const auto once = [](bool& flag) {
    const bool isFirst = !flag;
    flag = true;
    return isFirst;
  };
  if (equalsIgnoringCase(name, "Host")) {
    if (!once(seen.host) || value.empty()) return kBadRequest;
    request.host = value;
  } else if (equalsIgnoringCase(name, "Origin")) {
    if (!once(request.hasOrigin)) return kBadRequest;
    request.origin = value;
  } else if (equalsIgnoringCase(name, "Content-Type")) {
    if (!once(seen.contentType)) return kBadRequest;
    request.contentType = value;
  } else if (equalsIgnoringCase(name, "Content-Length")) {
    if (!once(seen.contentLength)) return kBadRequest;
    const bool isNumber = !value.empty() && std::all_of(value.begin(), value.end(), isDigit);
    if (!isNumber) return kBadRequest;
    if (!parseDecimal(value, request.contentLength)) return 413;
  } else if (equalsIgnoringCase(name, "Transfer-Encoding")) {
    return 501;
  } else if (equalsIgnoringCase(name, "Expect")) {
    return 417;
  } else if (equalsIgnoringCase(name, "If-None-Match")) {
    request.ifNoneMatch = value;
  } else if (equalsIgnoringCase(name, "Connection")) {
    if (equalsIgnoringCase(value, "close")) request.keepAlive = false;
  }
  return kOk;
}

bool isHostCharacter(char c) {
  const char lower = toLower(c);
  return isDigit(c) || (lower >= 'a' && lower <= 'z') || c == '-' || c == '.' || c == '_';
}

}  // namespace

size_t findHttpHeadEnd(std::string_view data, size_t searchedBytes) {
  constexpr std::string_view kEnd = "\r\n\r\n";
  const size_t start = searchedBytes < kEnd.size() ? 0 : searchedBytes - (kEnd.size() - 1);
  const size_t found = data.find(kEnd, start);
  return found == std::string_view::npos ? 0 : found + kEnd.size();
}

uint16_t parseHttpHead(std::string_view head, HttpRequest& request) {
  constexpr std::string_view kLineEnd = "\r\n";
  request = HttpRequest();
  if (head.size() > kMaxHttpHeadBytes) return 431;

  SeenHeaders seen;
  bool isRequestLine = true;
  size_t headers = 0;
  for (;;) {
    const size_t end = head.find(kLineEnd);
    if (end == std::string_view::npos) return kBadRequest;
    const std::string_view line = head.substr(0, end);
    head.remove_prefix(end + kLineEnd.size());
    uint16_t status = kOk;
    if (isRequestLine) {
      status = parseRequestLine(line, request);
      isRequestLine = false;
    } else if (line.empty()) {
      break;
    } else if (++headers > kMaxHttpHeaders) {
      return 431;
    } else {
      status = parseHeader(line, request, seen);
    }
    if (status != kOk) return status;
  }
  return seen.host && head.empty() ? kOk : kBadRequest;
}

bool isJsonContentType(std::string_view contentType) {
  return equalsIgnoringCase(trim(contentType.substr(0, contentType.find(';'))),
                            "application/json");
}

const char* httpReason(uint16_t status) {
  switch (status) {
    case 200: return "OK";
    case 201: return "Created";
    case 204: return "No Content";
    case 304: return "Not Modified";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 408: return "Request Timeout";
    case 409: return "Conflict";
    case 413: return "Content Too Large";
    case 415: return "Unsupported Media Type";
    case 417: return "Expectation Failed";
    case 431: return "Request Header Fields Too Large";
    case 500: return "Internal Server Error";
    case 501: return "Not Implemented";
    case 503: return "Service Unavailable";
    case 505: return "HTTP Version Not Supported";
    case 507: return "Insufficient Storage";
    default: return "Unknown";
  }
}

bool isIpv4Address(std::string_view text) {
  for (int part = 0; part < 4; ++part) {
    const size_t dot = text.find('.');
    if ((dot == std::string_view::npos) != (part == 3)) return false;
    const std::string_view digits = text.substr(0, dot);
    uint32_t value = 0;
    if (digits.size() > 3 || !parseDecimal(digits, value) || value > 255) return false;
    if (digits.size() > 1 && digits.front() == '0') return false;
    if (dot != std::string_view::npos) text.remove_prefix(dot + 1);
  }
  return true;
}

bool HostPolicy::allow(std::string_view host) {
  if (count_ >= hosts_.size() || host.empty() || host.size() > kMaxHostBytes) return false;
  if (!std::all_of(host.begin(), host.end(), isHostCharacter)) return false;
  Host& entry = hosts_[count_++];
  std::copy(host.begin(), host.end(), entry.text.begin());
  entry.size = static_cast<uint8_t>(host.size());
  return true;
}

bool HostPolicy::acceptsHost(std::string_view hostAndPort) const {
  std::string_view host = hostAndPort;
  uint32_t port = 80;
  const size_t colon = hostAndPort.rfind(':');
  const bool isIpv6 = !hostAndPort.empty() && hostAndPort.back() == ']';
  if (colon != std::string_view::npos && !isIpv6) {
    if (!parseDecimal(hostAndPort.substr(colon + 1), port)) return false;
    host = hostAndPort.substr(0, colon);
  }
  if (port != port_) return false;
  if (localhost_ &&
      (equalsIgnoringCase(host, "localhost") || host == "127.0.0.1" || host == "[::1]")) {
    return true;
  }
  if (anyIpv4_ && isIpv4Address(host)) return true;
  return std::any_of(hosts_.begin(), hosts_.begin() + static_cast<std::ptrdiff_t>(count_),
                     [&](const Host& known) { return equalsIgnoringCase(host, known.view()); });
}

bool HostPolicy::accepts(const HttpRequest& request) const {
  if (!acceptsHost(request.host)) return false;
  if (!request.hasOrigin) return true;
  constexpr std::string_view kScheme = "http://";
  return request.origin.substr(0, kScheme.size()) == kScheme &&
         equalsIgnoringCase(request.origin.substr(kScheme.size()), request.host);
}

}  // namespace uniglow

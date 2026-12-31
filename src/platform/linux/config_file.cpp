// SPDX-License-Identifier: GPL-3.0-or-later
#include "platform/linux/config_file.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string_view>

namespace uniglow {

namespace {

constexpr size_t kMaxSize = 64 * 1024;

std::string_view trim(std::string_view text) {
  constexpr std::string_view kSpace = " \t\r";
  const size_t first = text.find_first_not_of(kSpace);
  if (first == std::string_view::npos) return {};
  return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

bool applyLine(std::string_view line, Options& options, std::string& problem) {
  if (line.find('\0') != std::string_view::npos) {
    problem = "not a text file";
    return false;
  }
  line = trim(line);
  if (line.empty() || line[0] == '#') return true;
  const size_t equals = line.find('=');
  if (equals == std::string_view::npos) {
    problem = "expected \"name = value\"";
    return false;
  }
  const std::string name(trim(line.substr(0, equals)));
  const std::string value(trim(line.substr(equals + 1)));
  if (!isSetting(name)) {
    problem = "unknown setting " + name;
    return false;
  }
  // No shell replaces "~" here, and the working directory of a service is a surprise.
  const bool isDirectory = name == "data" || name == "web";
  if (isDirectory && (value.empty() || value[0] != '/')) {
    problem = name + " needs a full path that starts with /";
    return false;
  }
  if (!applySetting(name, value, options)) {
    problem = "invalid value for " + name + ": " + value;
    return false;
  }
  return true;
}

// Tests use another file, so that they never depend on the computer.
std::string systemConfigFile() {
  const char* const path = std::getenv("UNIGLOW_SYSTEM_CONFIG");
  return path && path[0] != '\0' ? path : "/etc/uniglow/uniglow.conf";
}

}  // namespace

std::vector<std::string> defaultConfigFiles() {
  std::vector<std::string> files;
  const std::string directory = xdgDirectory("XDG_CONFIG_HOME", ".config");
  if (!directory.empty()) files.push_back(directory + "/uniglow/uniglow.conf");
  files.push_back(systemConfigFile());
  return files;
}

ConfigResult loadConfigFile(const std::string& path, Options& options, std::string& problem) {
  const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(path.c_str(), "re"),
                                                             std::fclose);
  if (!file) {
    const bool missing = errno == ENOENT || errno == ENOTDIR;
    problem = "cannot open " + path + ": " + std::strerror(errno);
    return missing ? ConfigResult::Missing : ConfigResult::Invalid;
  }
  std::string content(kMaxSize + 1, '\0');
  content.resize(std::fread(content.data(), 1, content.size(), file.get()));
  if (std::ferror(file.get())) {
    problem = "cannot read " + path + ": " + std::strerror(errno);
    return ConfigResult::Invalid;
  }
  if (content.size() > kMaxSize) {
    problem = path + " is larger than 64 KB";
    return ConfigResult::Invalid;
  }

  std::string_view rest = content;
  for (int number = 1; !rest.empty(); ++number) {
    const size_t end = rest.find('\n');
    if (!applyLine(rest.substr(0, end), options, problem)) {
      problem = path + ", line " + std::to_string(number) + ": " + problem;
      return ConfigResult::Invalid;
    }
    rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
  }
  return ConfigResult::Loaded;
}

}  // namespace uniglow

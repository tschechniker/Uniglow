// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace uniglow {

enum class DmxChoice : uint8_t {
  Auto,  // a uDMX adapter as soon as one is connected
  Udmx,
  Simulated,
};

struct Options {
  bool help = false;
  std::string configFile;  // empty: use the default if it exists

  uint16_t port = 8080;  // 0 lets the system choose
  std::string listenAddress = "127.0.0.1";
  std::vector<std::string> allowedHosts;
  std::string dataDirectory;  // empty: use the default
  std::string webDirectory;  // empty: use the built-in files

  DmxChoice dmx = DmxChoice::Auto;

  bool demo = false;
  bool fast = false;
  uint32_t seconds = 40;
};

// Returns false and explains the problem if the arguments are not valid.
bool parseOptions(int argc, const char* const* argv, Options& options, std::string& problem);

// The settings that the configuration file and the command line share. Their
// names have no leading dashes.
bool isSetting(std::string_view name);

// Returns false if the value is not valid.
bool applySetting(std::string_view name, const std::string& value, Options& options);

// A base directory of the XDG rules. The fallback is relative to the home
// directory. Empty if there is no home.
std::string xdgDirectory(const char* variable, const char* fallback);

// Where data belongs according to the XDG rules, or empty if there is no home.
std::string defaultDataDirectory();

void printUsage(std::FILE* file);

}  // namespace uniglow

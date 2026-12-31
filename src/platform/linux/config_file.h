// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "platform/linux/options.h"

namespace uniglow {

enum class ConfigResult : uint8_t { Loaded, Missing, Invalid };

// Reads lines like "port = 8080" with the names of the command line options.
// Explains the problem unless the result is Loaded. The options are only
// complete if the result is Loaded.
ConfigResult loadConfigFile(const std::string& path, Options& options, std::string& problem);

// Where the file may be, the most important place first: the one of the user
// according to the XDG rules, then the one of the computer. Only the first file
// that exists counts.
std::vector<std::string> defaultConfigFiles();

}  // namespace uniglow

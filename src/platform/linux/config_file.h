// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <string>

#include "platform/linux/options.h"

namespace uniglow {

enum class ConfigResult : uint8_t { Loaded, Missing, Invalid };

// Reads lines like "port = 8080" with the names of the command line options.
// Explains the problem unless the result is Loaded. The options are only
// complete if the result is Loaded.
ConfigResult loadConfigFile(const std::string& path, Options& options, std::string& problem);

// Where the file belongs according to the XDG rules, or empty if there is no home.
std::string defaultConfigFile();

}  // namespace uniglow

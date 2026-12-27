// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace uniglow {

// Runs the built-in demo show and prints the DMX channels. Returns the exit
// code of the program.
int runConsoleDemo(uint32_t seconds, bool fast);

}  // namespace uniglow

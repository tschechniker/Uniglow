// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "platform/esp32/dmx_output.h"
#include "uniglow/dmx.h"

// Checks the DMX signal on the board, without a cable or a light. Only part of
// the environment esp32s3_n16r8_selftest, never of a release.
//
// UART2 reads the pin of the output through the GPIO matrix and compares the
// start code, length and content of every frame. The capture unit of the motor
// controller measures the break, the mark after it and the period.
namespace uniglow::selftest {

// Must be called before the output starts, on the core that does not send.
bool start(const EspDmxOutput& output);

// Every frame must be announced before it is given to the output.
void expect(const Universe& universe);

// Sends test images that change with every frame. Leaves some out on purpose,
// so that the output has to repeat the one before. Runs in the task that the
// output notifies.
void sendTestImages(EspDmxOutput& output, uint32_t count);

}  // namespace uniglow::selftest

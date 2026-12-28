// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "driver/gpio.h"

// The only place that knows pins. platformio.ini defines the board.
//
// Never use strapping pins (0, 3, 45, 46), USB (19, 20), flash and PSRAM
// (26 to 37) or the serial console (43, 44). GPIO4 to 7 are reserved for an I2S
// converter with MCLK, BCLK, WS and DIN. They are free on all boards.

namespace uniglow::pins {

#if defined(UNIGLOW_BOARD_ESP32S3_N16R8)
constexpr gpio_num_t kDmxTx = GPIO_NUM_21;
#elif defined(UNIGLOW_BOARD_ARDUINO_NANO_ESP32)
constexpr gpio_num_t kDmxTx = GPIO_NUM_21;  // labeled D10
#elif defined(UNIGLOW_BOARD_LOLIN_S3)
// Low for about 60 us when the power is switched on. That is shorter than any
// valid break. GPIO21 would not do this, but is not confirmed on the headers.
constexpr gpio_num_t kDmxTx = GPIO_NUM_17;
#else
#error "Unknown board. Define UNIGLOW_BOARD_... in platformio.ini and add its pins here."
#endif

}  // namespace uniglow::pins

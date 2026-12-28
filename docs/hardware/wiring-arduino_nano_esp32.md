<!-- Created by scripts/wiring_diagrams.py from wiring.json, do not edit. -->

# Wiring: Arduino Nano ESP32

Part of the [build guide](README.md). Follow its steps, some measurements come before the wiring.

[![Wiring diagram](wiring-arduino_nano_esp32.svg)](wiring-arduino_nano_esp32.svg)

The board is shown from its component side, with the antenna at the top and the USB port at the bottom. The pin numbers in the table count from the top. Open the image to enlarge it.

## This board

- **Not tested on a real board.** The pins come from the [pinout](https://docs.arduino.cc/resources/pinouts/ABX00083-full-pinout.pdf) and the [schematic](https://docs.arduino.cc/resources/schematics/ABX00083-schematics.pdf) of Arduino. Their drawings show the USB port at the top, this one shows it at the bottom.
- **Power goes through the USB port of the board**, over a short cable inside the case. The board has no 5 V input: `VIN` needs 6 to 21 V according to the [datasheet](https://docs.arduino.cc/resources/datasheets/ABX00083-datasheet.pdf).
- **Never feed `VBUS`.** The pin is connected to the USB port without a diode, so a computer would be fed as well.
- **To flash,** unplug the 5 V supply, pull the internal plug and connect the computer to the same port. Both can never be connected at once. The MAX485 module has no power during this time, and R1 limits the current into DI.

## Power

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| P1 | 5 V inlet `+5V` | F1 | +5 V | red | Measure which wire of the socket is positive, do not trust its color |
| P2 | F1 | +5V distributor | +5 V | red | Behind the fuse |
| P3 | 5 V inlet `GND` | GND distributor | GND | black |  |
| P4 | +5V distributor | Internal USB-C plug `VBUS` | +5 V | red | USB-C plug on a short cable, plugged into the USB port of the board |
| P5 | GND distributor | Internal USB-C plug `GND` | GND | black |  |
| P6 | +5V distributor | MAX485 `VCC` | +5 V | red |  |
| P7 | GND distributor | MAX485 `GND` | GND | black |  |
| P8 | +5V distributor | MAX485 `DE` | +5 V | red | Always high: Uniglow only sends |
| P9 | +5V distributor | MAX485 `RE` | +5 V | red | Always high: the receiver stays off |
| P10 | +5V distributor | C1 `+` | +5 V | red | C1, watch the polarity |
| P11 | GND distributor | C1 `-` | GND | black | C1, side with the stripe |
| P12 | GND distributor | Board `GND`, left pin 4 | GND | black | Keeps the ground connected while the plug is out for flashing |

## DMX

**Never connect `RO`.** It carries 5 V and can damage the ESP32.

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| D1 | Board `D10` (GPIO21), left pin 13 | R1 | DMX | yellow | R1 = 1 kΩ, always |
| D2 | R1 | MAX485 `DI` | DMX | yellow | Connect only after the [measurement](README.md#4-check-the-modules) |
| D3 | R1, side of the module | R2 | DMX | yellow | R2 = 20 kΩ. Only if the module has about 10 kΩ between DI and VCC |
| D4 | R2 | GND distributor | GND | black | If the module has no resistor: R2 = 10 kΩ, and this end goes to 3.3 V instead |
| D5 | MAX485 `B` | XLR `2` | data - | blue | Twist D5 and D6 |
| D6 | MAX485 `A` | XLR `3` | data + | green | Twist D5 and D6 |
| D7 | MAX485 `GND` | XLR `1` | GND | black | Shield of the DMX cable |

## Audio (optional)

The firmware does not use the line input yet. You can leave out this part.

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| A1 | +5V distributor | PCM1808 `+5V` | +5 V | red | Analog supply |
| A2 | Board `3V3`, right pin 14 | PCM1808 `3.3V` | 3.3 V | orange | Digital supply, about 8 mA. Never 5 V |
| A3 | GND distributor | PCM1808 `GND` | GND | black |  |
| A4 | Board `A3` (GPIO4), right pin 9 | PCM1808 `SCK` | MCLK | purple | GPIO4 |
| A5 | Board `D2` (GPIO5), left pin 5 | PCM1808 `BCK` | BCLK | brown | GPIO5 |
| A6 | Board `D3` (GPIO6), left pin 6 | PCM1808 `LRC` | WS | grey | GPIO6 |
| A7 | Board `D4` (GPIO7), left pin 7 | PCM1808 `OUT` | DIN | blue | GPIO7 |
| A8 | GND distributor | PCM1808 `MD0` | GND | black | Low: slave mode. Measure first |
| A9 | GND distributor | PCM1808 `MD1` | GND | black | Low: slave mode. Measure first |
| A10 | GND distributor | PCM1808 `FMT` | GND | black | Low: I2S format. Some boards are misprinted as `FMY`. Measure first |
| A11 | Line input `Tip` | PCM1808 `LIN` | left | white | Inside the shielded cable |
| A12 | Line input `Ring` | PCM1808 `RIN` | right | yellow | Inside the shielded cable |
| A13 | Line input `Sleeve` | PCM1808 `GND` next to the inputs | audio GND | black | The shield. Goes to the GND pin next to the inputs, not to the distributor. Find it with the multimeter |

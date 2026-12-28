<!-- Created by scripts/wiring_diagrams.py from wiring.json, do not edit. -->

# Wiring: ESP32-S3-DevKitC-1 N16R8

Part of the [build guide](README.md). Follow its steps, some measurements come before the wiring.

[![Wiring diagram](wiring-esp32s3_n16r8.svg)](wiring-esp32s3_n16r8.svg)

The board is shown from its component side, with the antenna at the top and the USB port at the bottom. The pin numbers in the table count from the top. Open the image to enlarge it.

## This board

- The pin order is the same on the board from Espressif and on the clone this guide was written for. **Compare the labels on your board before you solder.**
- **Clones with a pin `5Vin`:** leave the solder bridge `IN-OUT` open. The schematic of a similar clone (YD-ESP32-S3) has a diode between `5Vin` and the regulator, and the bridge bypasses it. There is no schematic for every clone, so [measure it](README.md#4-check-the-modules).
- **While you flash over USB:** with `IN-OUT` open, the MAX485 module has no power. R1 limits the current into DI during this time. On a board from Espressif, USB also powers the distributor.
- GPIO35 to GPIO37 are on the pin header, but the PSRAM uses them. Never connect them.

## Power

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| P1 | 5 V inlet `+5V` | F1 | +5 V | red | Measure which wire of the socket is positive, do not trust its color |
| P2 | F1 | +5V distributor | +5 V | red | Behind the fuse |
| P3 | 5 V inlet `GND` | GND distributor | GND | black |  |
| P4 | +5V distributor | Board `5Vin`, left pin 21 | +5 V | red | Leave the solder bridge `IN-OUT` open. Boards from Espressif label this pin `5V` |
| P5 | GND distributor | Board `GND`, left pin 22 | GND | black |  |
| P6 | +5V distributor | MAX485 `VCC` | +5 V | red |  |
| P7 | GND distributor | MAX485 `GND` | GND | black |  |
| P8 | +5V distributor | MAX485 `DE` | +5 V | red | Always high: Uniglow only sends |
| P9 | +5V distributor | MAX485 `RE` | +5 V | red | Always high: the receiver stays off |
| P10 | +5V distributor | C1 `+` | +5 V | red | C1, watch the polarity |
| P11 | GND distributor | C1 `-` | GND | black | C1, side with the stripe |

## DMX

**Never connect `RO`.** It carries 5 V and can damage the ESP32.

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| D1 | Board `21` (GPIO21), right pin 18 | R1 | DMX | yellow | R1 = 1 kΩ, always |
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
| A2 | Board `3V3`, left pin 1 | PCM1808 `3.3V` | 3.3 V | orange | Digital supply, about 8 mA. Never 5 V |
| A3 | GND distributor | PCM1808 `GND` | GND | black |  |
| A4 | Board `4` (GPIO4), left pin 4 | PCM1808 `SCK` | MCLK | purple | GPIO4 |
| A5 | Board `5` (GPIO5), left pin 5 | PCM1808 `BCK` | BCLK | brown | GPIO5 |
| A6 | Board `6` (GPIO6), left pin 6 | PCM1808 `LRC` | WS | grey | GPIO6 |
| A7 | Board `7` (GPIO7), left pin 7 | PCM1808 `OUT` | DIN | blue | GPIO7 |
| A8 | GND distributor | PCM1808 `MD0` | GND | black | Low: slave mode. Measure first |
| A9 | GND distributor | PCM1808 `MD1` | GND | black | Low: slave mode. Measure first |
| A10 | GND distributor | PCM1808 `FMT` | GND | black | Low: I2S format. Some boards are misprinted as `FMY`. Measure first |
| A11 | Line input `Tip` | PCM1808 `LIN` | left | white | Inside the shielded cable |
| A12 | Line input `Ring` | PCM1808 `RIN` | right | yellow | Inside the shielded cable |
| A13 | Line input `Sleeve` | PCM1808 `GND` next to the inputs | audio GND | black | The shield. Goes to the GND pin next to the inputs, not to the distributor. Find it with the multimeter |

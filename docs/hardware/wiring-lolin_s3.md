<!-- Created by scripts/wiring_diagrams.py from wiring.json, do not edit. -->

# Wiring: LOLIN S3

Part of the [build guide](README.md). Follow its steps, some measurements come before the wiring.

[![Wiring diagram](wiring-lolin_s3.svg)](wiring-lolin_s3.svg)

The board is shown from its component side, with the antenna at the top and the USB port at the bottom. The pin numbers in the table count from the top. Open the image to enlarge it.

## This board

- **Not tested on a real board.** The pins come from the [schematic](https://www.wemos.cc/en/latest/_static/files/sch_s3_v1.0.0.pdf) and the [pin image](https://www.wemos.cc/en/latest/s3/s3.html) of the manufacturer.
- **While you flash over USB:** a diode protects the computer, but USB also feeds the distributor and the 5 V inlet with about 4.6 V. Always unplug the 5 V supply first.

## Power

| Wire | From | To | Signal | Color | Note |
|---|---|---|---|---|---|
| P1 | 5 V inlet `+5V` | F1 | +5 V | red | Measure which wire of the socket is positive, do not trust its color |
| P2 | F1 | +5V distributor | +5 V | red | Behind the fuse |
| P3 | 5 V inlet `GND` | GND distributor | GND | black |  |
| P4 | +5V distributor | Board `5V`, left pin 19 | +5 V | red | Goes directly to the 3.3 V regulator |
| P5 | GND distributor | Board `GND`, left pin 20 | GND | black |  |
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
| D1 | Board `17` (GPIO17), left pin 10 | R1 | DMX | yellow | R1 = 1 kΩ, always |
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
| A2 | Board `3V`, left pin 1 | PCM1808 `3.3V` | 3.3 V | orange | Digital supply, about 8 mA. Never 5 V |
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

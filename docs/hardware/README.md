# Build guide

This guide shows how to build a Uniglow device with a DMX output and one central 5 V supply. A line input is prepared but optional: **the firmware does not analyze audio yet.**

| Board | Wiring | Tested |
|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 | [diagram and table](wiring-esp32s3_n16r8.md) | Only the DMX signal, on one board without a light |
| LOLIN S3 | [diagram and table](wiring-lolin_s3.md) | Not on a real board |
| Arduino Nano ESP32 | [diagram and table](wiring-arduino_nano_esp32.md) | Not on a real board |

> **Nobody has built this device yet.** The wiring comes from schematics and datasheets. Do every measurement in this guide, and stop if a result differs.

> **No galvanic isolation:** a fault in a light or a different ground potential can damage the ESP32 and a computer connected to it. Use an isolated RS485 module if you are not sure about your installation.

## Parts

| Part | Amount | Note |
|---|---|---|
| Supported ESP32 board | 1 | With 16 MB of flash and 8 MB of PSRAM, see [Uniglow on the ESP32](../esp32.md#install-on-the-esp32) |
| RS485 module with MAX485, 5 V | 1 | With the pins DI, DE, RE and RO |
| XLR socket, 3 pins, female, for a panel | 1 | |
| USB-C socket for a panel, 2 wires | 1 | Better: one with **5.1 kΩ resistors on CC1 and CC2**. It also works with C-to-C cables. |
| Resistor 1 kΩ | 1 | R1 |
| Resistor 20 kΩ or 10 kΩ | 1 | R2, depends on a [measurement](#4-check-the-modules) |
| Resettable fuse, 1.1 A hold current, at least 6 V | 1 | F1 |
| Electrolytic capacitor 220 µF, at least 10 V | 1 | C1 |
| Perfboard or terminals for the +5V and GND distributors | 1 | About 8 connections each |
| Female pin headers | 1 set | So that you can take out the board |
| Wire 0.25 mm² (AWG 24) | 1 m | +5 V and GND |
| Wire AWG 26 to 28 | 1 m | Signals |
| Heat-shrink tubing, M3 screws and nuts for the XLR socket | | |
| **Only for the Nano ESP32:** USB-C plug on a short cable with 2 wires | 1 | Powers the board from the distributor |
| **Optional:** PCM1808 module | 1 | Line input |
| **Optional:** 3.5 mm stereo socket for a panel, shielded cable with 2 wires | 1 | Line input |
| USB power supply 5 V, 2 A, with a **USB-A** port, and an A-to-C cable | 1 | Outside of the case |
| DMX cable and DMX terminator plug with 120 Ω | 1 | Outside of the case |

You also need a soldering iron, a multimeter, a wire stripper, a screwdriver and a USB data cable. A printable case is planned.

### Power supply

| Consumer | Peak current at 5 V |
|---|---|
| ESP32 board | 500 mA. The chip needs up to 340 mA for Wi-Fi, and [Espressif](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf) asks for a supply of at least 500 mA. |
| MAX485 module | 84 mA at most: 5 V across the two 120 Ω terminators in parallel, plus 0.9 mA for the [chip](https://www.analog.com/en/products/max485.html) |
| PCM1808 module | 19 mA: 11 mA from 5 V and 8 mA from the 3.3 V of the board, see the [datasheet](https://www.ti.com/lit/ds/symlink/pcm1808.pdf) |
| **Sum** | **about 0.6 A** |

A supply with 1 A is enough, 2 A leave a reserve. The device has no diode against reversed polarity, because its voltage drop would take the MAX485 below its minimum of 4.75 V. You measure the polarity instead.

## Rules for the power supply

1. **The USB-C socket in the case is the only 5 V input.** The USB port of the board is for flashing and for the monitor.
2. **Unplug the 5 V supply before you connect a computer.** Otherwise, two supplies can feed each other.
3. **Use only an A-to-C cable** for the 5 V input, unless the socket has the resistors on CC1 and CC2. Without them, a C-to-C cable supplies no power.

## Build

Wire numbers such as `D1` refer to the diagram and the tables of [your board](#build-guide). Keep the device without power until step 6.

### 1. Check the board

Compare the labels on your board with the diagram, pin by pin. Clones can differ.

Only for a DevKitC-1 clone with a pin `5Vin`: leave the solder bridge `IN-OUT` open. Connect only a USB cable and measure between `5Vin` and `GND`.

| Result | Meaning |
|---|---|
| clearly below 4 V | As expected: USB does not feed the pin. |
| 4 V or more | USB feeds the pin, as on the board from Espressif. Rule 2 is then even more important. |

### 2. Check the 5 V input

Connect only the USB-C socket to the power supply, and nothing else. Measure 4.75 to 5.25 V between its two wires, and mark the positive one. **Do not trust the colors.** Unplug it again.

### 3. Build the distributors

1. Solder the fuse F1 into the positive wire (`P1`, `P2`), and connect the ground (`P3`).
2. Connect C1 (`P10`, `P11`). The stripe marks the negative side.
3. Prepare the wires to the board and to the modules, but do not connect them yet.

### 4. Check the modules

Measure the modules without power and without any wires.

**MAX485, between DI and VCC.** This measurement is mandatory:

| Result | R2 |
|---|---|
| about 10 kΩ | **20 kΩ between DI and GND.** Otherwise, up to 5 V reach the ESP32 while it starts, and it tolerates about 3.6 V. |
| no connection | **10 kΩ between DI and 3.3 V.** In the diagram, `D4` then goes to the 3.3 V pin of the board instead of GND. |
| anything else | Stop. This guide does not cover the module. |

**MAX485, between DE and VCC, and between RE and VCC.** The chip only sends while DE is high, and it has no pull-up resistors of its own. Many modules add them:

| Result | `P8` and `P9` |
|---|---|
| about 10 kΩ on both | The module already pulls DE and RE high. You can leave out both wires, but they do no harm. |
| anything else | Both wires are needed. Without them the pins may float: DMX can seem to work and fail later. |

**MAX485, between A and B:** about 120 Ω means that the module has a terminator. This is right as long as Uniglow is at the beginning of the DMX line.

**PCM1808,** only for the line input:

1. Find all pins with a connection to `GND`. One of them must be next to `LIN` and `RIN`.
2. Measure `MD0`, `MD1` and `FMT` against `3.3V` and `+5V`. If one of them is connected directly (below 10 Ω), do not connect it to GND. The module is then set to another mode.

### 5. Connect DMX

1. Connect the supply of the MAX485 module (`P6`, `P7`), and tie `DE` and `RE` to +5 V (`P8`, `P9`). Only a module with its own pull-up resistors works without `P8` and `P9`, see [step 4](#4-check-the-modules).
2. Solder R1 and R2 close to the module (`D1` to `D4`). **R1 = 1 kΩ is always needed.** It limits the current into DI if the ESP32 runs while the module has no power, for example during flashing. This lowers the risk, but the datasheet does not name a permitted current.
3. Connect the XLR socket: pin 1 to GND, pin 2 to B, pin 3 to A (`D5` to `D7`). The numbers are printed next to the contacts.
4. **Never connect RO.** It carries 5 V and can damage the ESP32.
5. Connect the pin headers for the board (`P4`, `P5`, on the Nano also `P12`). Do not insert the board yet.

### 6. Measure before the first start

The ESP32 board is **not** inserted. On the Nano, the internal USB-C plug is not connected either.

1. Without power: measure the resistance between +5 V and GND on the distributor. It rises while C1 charges. If it stays below 100 Ω, look for a short circuit.
2. Without power: check that no wire goes to `RO`.
3. Connect the power supply. Measure 4.75 to 5.25 V on the distributor, with the right polarity.
4. Measure the same voltage where the board gets its 5 V: at the socket of the 5 V pin, or at the internal USB-C plug of the Nano.
5. Measure against GND at **all other sockets that have a wire**. With R2 = 20 kΩ, the DMX pin has about 3.3 V. With R2 = 10 kΩ, it has about 0 V, because the board does not supply 3.3 V yet. **More than 3.6 V on any of them would damage the ESP32.**
6. Unplug the power supply and insert the board.

### 7. Flash the firmware

1. Unplug the 5 V supply and the DMX cable. On the Nano, also pull the internal USB-C plug.
2. Connect the computer to the USB port of the board and follow [Install on the ESP32](../esp32.md#install-on-the-esp32). The preparation of the Nano is described there as well.
3. Unplug the computer. On the Nano, connect the internal USB-C plug again.

The MAX485 module has no power during flashing on the Nano and on most clones of the DevKitC-1. This is expected.

### 8. Test

1. Connect the 5 V supply, but no light. After a few seconds, the Wi-Fi network appears. [Connect to it](../esp32.md#connect-to-the-esp32).
2. Open the DMX monitor in the web interface. It must not show an error.
3. Unplug the power supply. Connect **one** light, and a terminator with 120 Ω between pins 2 and 3 at the last light.
4. Set the address and the channel mode of the light to match a fixture in Uniglow. Connect the power supply and change the brightness.
5. After ten minutes, unplug the power supply and check that no part is hot.

For the DevKitC-1, there is also a [self-test of the DMX signal](../development.md#build-the-firmware).

## Optional: line input

> **Prepared only.** The current firmware does not use GPIO4 to GPIO7. The assignment of the four pins is a proposal and can still change.

> **Line level only.** Never connect the output of an amplifier or a loudspeaker. The converter reaches its maximum at 3 V peak to peak (about 1.06 V RMS). Consumer devices stay below this, professional studio devices can exceed it.

### Find the contacts of the socket

Plug a cable with a 3.5 mm stereo plug into the socket. Use the continuity test of the multimeter between the free plug and the solder lugs:

| Part of the plug | Signal | Goes to |
|---|---|---|
| Tip | left | `LIN` (`A11`) |
| Ring in the middle | right | `RIN` (`A12`) |
| Sleeve, next to the cable | audio GND | the GND pin next to `LIN` and `RIN` (`A13`) |

Mark the lugs before you solder. Without a plug, some sockets connect their contacts differently.

### Connect the module

1. Connect the socket with a short shielded cable. The shield is the audio GND. **It goes only to the GND pin next to the inputs, not to the distributor.** Otherwise, the current of the other parts flows through the audio ground.
2. Connect both supplies: `+5V` to the distributor (`A1`), and `3.3V` to the 3.3 V pin of the board (`A2`). **Never connect 5 V to `3.3V`.** The module takes about 8 mA from the board, which the regulators of the LOLIN S3 and the Nano supply easily. The regulator of a clone is unknown.
3. Connect `GND` (`A3`) and the four signals (`A4` to `A7`). Keep these wires below 10 cm.
4. Connect `MD0`, `MD1` and `FMT` to GND (`A8` to `A10`). According to the [datasheet](https://www.ti.com/lit/ds/symlink/pcm1808.pdf), this selects slave mode and the I2S format with 24 bits.
5. Keep the audio cable away from the DMX and 5 V wires. If they must cross, then at a right angle.
6. Repeat [the measurements before the first start](#6-measure-before-the-first-start).

## Troubleshooting

| Problem | Check |
|---|---|
| Nothing happens with a C-to-C cable | The socket has no resistors on CC1 and CC2. Use an A-to-C cable. |
| The board does not start | Measure 5 V at the board. Is the fuse hot? Then there is a short circuit. Does the board have PSRAM? |
| It starts only with USB | On a clone, measure at `5Vin`. On the Nano, check the internal USB-C plug. |
| It restarts again and again | Weak power supply or a thin cable. Measure at the distributor while a phone is connected. |
| No Wi-Fi | Keep metal and wires away from the antenna. |
| The DMX monitor works, but the light does not react | Compare address and channel mode. Swap A and B, because some modules label them the other way round. Are `DE` and `RE` at 5 V? |
| The light flickers | Is the terminator at the last light? Use a real DMX cable, not a microphone cable. |
| The light moves or flashes while the ESP32 starts | R2 is missing or has the wrong value. |
| The computer does not find the board | Use a data cable. Try the other USB port of the board. |

**Humming on the line input** will usually come from a ground loop, once the firmware supports audio: the music source and Uniglow are both connected to ground, through power supplies, a computer or the DMX cable.

1. Unplug the DMX cable. If the humming stops, the loop runs through the lights.
2. Run the music source on its battery. If the humming stops, the loop runs through its power supply.
3. Use an isolating transformer for line level (a "ground loop isolator") between the source and Uniglow. Never disconnect a protective earth.
4. Check that the shield goes only to the GND pin next to `LIN` and `RIN`.

## Open points

These points come from pictures, similar products or calculations and still have to be checked on real parts:

- the regulator, the diode at `5Vin` and the pin labels of DevKitC-1 clones
- the pins of the PCM1808 module, above all GND next to the inputs
- the position of the two rows of pins on the MAX485 module
- the behavior of DI while the MAX485 has no power, with R1 = 1 kΩ
- temperature and voltage with a real power supply and real lights
- everything on the LOLIN S3, on the Arduino Nano ESP32 and for audio

## Change the diagrams

`wiring.json` is the only source of the diagrams and tables. Edit it and run:

```sh
scripts/wiring_diagrams.py   # creates the wiring-*.svg and wiring-*.md files
test/hardware/run.py         # compares them with board_pins.h
```

# Uniglow on the ESP32

Install the firmware, connect your phone and wire the DMX output.

## Install on the ESP32

Three boards are supported. All have an ESP32-S3, 16 MB of flash and 8 MB of PSRAM.

| Board | `<board>` | Tested |
|---|---|---|
| ESP32-S3-DevKitC-1 N16R8 | `esp32s3_n16r8` | briefly |
| LOLIN S3 | `lolin_s3` | not on a real board |
| Arduino Nano ESP32 | `arduino_nano_esp32` | not on a real board |

> **PSRAM is required:** the ESP32-S3-DevKitC-1 is sold in several variants. Only the one with N16R8 works, the firmware does not start on boards without PSRAM.

Download the complete image for your board from the [releases page](https://github.com/tschechniker/Uniglow/releases) and write it with [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32s3/).

```sh
esptool --chip esp32s3 write-flash 0x0 uniglow-*-<board>-full.bin
```

Your show is kept, see [What the ESP32 saves](#what-the-esp32-saves). Later versions can be [installed over Wi-Fi](#update-over-wi-fi).

**Arduino Nano ESP32:** before the first installation, connect the pins `B1` and `GND`, press the reset button and remove the connection. The board is then ready for esptool. Press reset again after writing. Erase the flash once with `esptool --chip esp32s3 erase-flash` before you write the image: Uniglow never overwrites data that it does not know, and Arduino may have left some. Uniglow replaces the bootloader of Arduino. To use Arduino sketches again, follow [Arduino's instructions](https://support.arduino.cc/hc/en-us/articles/9810414060188-Reset-the-Arduino-bootloader-on-the-Nano-ESP32).

Not tested yet: a real light, Android, three browsers at the same time and running for a long time.

## Connect to the ESP32

The ESP32 opens its own Wi-Fi network. It never joins another one, so you need neither a router nor the internet.

1. Connect your phone to the network `Uniglow-XXXX`. The last four characters differ from device to device. The password is `uniglow-light`.
2. If the phone warns that there is no internet, stay connected.
3. Open <http://192.168.4.1> in your browser. <http://uniglow/> can work as well, but not on phones that look up names over mobile data.

Up to four devices can connect, and three browsers can show live data at the same time.

> **Known password:** it is public, the same for all devices, and cannot be changed yet. Everyone within range can control the light and install other firmware.

## Update over Wi-Fi

Do not update during an event: the ESP32 restarts at the end, and the lights receive no signal for a moment. The first version with this function has to be installed over USB.

1. Download the file `uniglow-<version>-<board>-app.bin` for your board from the [releases page](https://github.com/tschechniker/Uniglow/releases) to your phone or computer, while it has internet.
2. Connect to the Wi-Fi of Uniglow and open **Advanced** in the menu.
3. Choose the file under **Firmware**, press **Install** and keep the page open.
4. After the restart, connect to the Wi-Fi again if your device does not do it itself.

If the transfer breaks or the file is damaged, the current version keeps running.

> **Use the file for your board:** Uniglow does not check this, and it does not return to the old version on its own. If it does not start or sends no signal any more, [install it over USB](#install-on-the-esp32). Always use the `full` file there, because after an update over Wi-Fi the ESP32 may ignore an `app` file written with esptool.

A new version can save shows in another format. Uniglow then runs the sample show and leaves the saved one unchanged. [Export your show](usage.md#back-up-and-move-a-show) before the update.

Updates over Wi-Fi are not tested on a real board yet.

## Connect lights

You need a module with a MAX485 and an XLR socket. Uniglow only sends, so DE and RE are always high.

This section describes the simplest setup, powered over the USB port of the board. The [build guide](hardware/README.md) describes a complete device with its own 5 V input, and has a wiring diagram for each board.

| MAX485 | ESP32-S3-DevKitC-1 | Arduino Nano ESP32 | LOLIN S3 |
|---|---|---|---|
| VCC, DE and RE | `5V` | `VBUS`, only if powered over USB | the 5 V pin, check the label |
| GND | `GND` | `GND` | `GND` |
| DI, through 1 kΩ | GPIO21 | `D10` (GPIO21) | GPIO17 |
| RO | not connected | not connected | not connected |

> **Never connect RO:** it carries 5 V and can damage the ESP32.

**Clones of the DevKitC-1:** some label the pin `5Vin` and do not supply 5 V there from USB. The module then has no power. Use the [build guide](hardware/README.md) for these boards.

**1 kΩ in series with DI** limits the current if the ESP32 runs while the module has no power. Connect the resistor from the table below on the side of the module.

**Measure before you connect DI.** Without power, measure the resistance between DI and VCC on the module:

| Result | Add |
|---|---|
| about 10 kΩ | 20 kΩ between DI and GND. Otherwise up to 5 V reach the ESP32 while it starts, and it tolerates about 3.6 V. |
| no connection | 10 kΩ between DI and 3.3 V |

In both cases, the line stays idle while the ESP32 starts or restarts, and the lights receive no random data.

| XLR socket, 3 or 5 pins | MAX485 |
|---|---|
| 1 | GND |
| 2 (data -) | B |
| 3 (data +) | A |

- **Terminator:** the last light needs 120 Ω between pins 2 and 3, for example a DMX terminator plug.
- **No reaction or flickering:** some modules label A and B the other way round. Swap them.

> **No galvanic isolation:** a fault in a light or a different ground potential can damage the ESP32 and a computer connected to it. Use an isolated RS485 module if you are not sure about your installation.

The DMX monitor in the web interface shows whether the output works. If it fails, every view says so.

Uniglow sends all 512 channels 40 times per second, with a break of at least 200 µs and a mark after break of at least 100 µs. If a frame is not ready in time, the last one is repeated.

GPIO4 to GPIO7 are reserved for an audio converter on all boards.

## What the ESP32 saves

| What | When |
|---|---|
| Scenes, fixtures, groups, switches and settings | at once, before the browser shows "Saved" |
| Running scenes, master dimmer, speed, blackout and the automatic mode | 10 seconds after somebody last changed one of them. Scenes that the automation has chosen do not count. |

If the power fails while Uniglow saves, you find either the old or the new version of a scene after the restart, never a damaged one.

The show has its own area in the flash. It depends on how you install a new version whether it is kept:

| Installation | Show |
|---|---|
| `esptool write-flash 0x0 ...-full.bin` | kept |
| [update over Wi-Fi](#update-over-wi-fi) | kept |
| `pio run -t upload` | kept |
| `esptool erase-flash`, or writing with the option `--erase-all` | **lost** |
| `pio run -t erase` | **lost** |

If the show cannot be read, or if an older or newer version of Uniglow has saved it in another format, the sample show runs. The web interface then says that nothing is saved, and the saved show stays as it is. This is the case for shows from version 0.2.0 and older. To start again with an empty storage, erase only the show:

```sh
esptool --chip esp32s3 erase-region 0x610000 0x200000
```

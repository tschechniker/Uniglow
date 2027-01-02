> **Experiment:** Uniglow was created as an experiment with [Claude Code](https://claude.com/claude-code). Use it at your own risk.
>
> **Hardly tested with real lights yet:** the ESP32 sends DMX over an RS485 module, but the signal has only been checked briefly on one board (ESP32-S3 N16R8) and without a light. On Linux, one uDMX USB adapter has been checked with real lights for about ten minutes. Music is simulated on the ESP32.
>
> **ESP32:** connect to the Wi-Fi network `Uniglow-XXXX` with the password `uniglow-light` and open <http://192.168.4.1>. The password is public, so everyone within range can control the light and install other firmware.

| File | For |
|---|---|
| `uniglow_@VERSION@_amd64.deb` | Debian and Ubuntu on PCs and servers |
| `uniglow_@VERSION@_arm64.deb` | Debian, Ubuntu and Raspberry Pi OS on 64-bit ARM, for example Raspberry Pi 3 and later |
| `uniglow-@VERSION@-linux-x86_64.tar.gz` | other Linux systems on PCs and servers |
| `uniglow-@VERSION@-linux-arm64.tar.gz` | other Linux systems on 64-bit ARM |
| `uniglow-@VERSION@-esp32s3_n16r8-full.bin` | ESP32-S3-DevKitC-1 N16R8 |
| `uniglow-@VERSION@-lolin_s3-full.bin` | LOLIN S3 (not tested on a real board) |
| `uniglow-@VERSION@-arduino_nano_esp32-full.bin` | Arduino Nano ESP32 (not tested on a real board) |
| `uniglow-@VERSION@-setup-skill.zip` | AI apps that can install skills and [write a show](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/docs/usage.md#set-up-with-an-ai) |

On Debian, Ubuntu and Raspberry Pi OS, the [APT repository](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/docs/linux.md#debian-ubuntu-and-raspberry-pi-os) installs the package and its updates.

The `full` files are complete images for address `0x0`. The `app` files are for [updates over Wi-Fi](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/docs/esp32.md#update-over-wi-fi). Boards without PSRAM are not supported.

All programs contain [lights from QLC+](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/library/README.md), converted for Uniglow, under the [Apache License 2.0](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/library/LICENSE).

The documentation explains the installation on [Linux](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/docs/linux.md) and on the [ESP32](https://github.com/tschechniker/Uniglow/blob/v@VERSION@/docs/esp32.md).


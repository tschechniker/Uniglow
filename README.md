# Uniglow

<img src="web/firefly.svg" alt="The Uniglow mascot, a waving firefly with a glowing tail" width="180">

Uniglow is an open-source controller for DMX lighting, including moving heads. It computes light and movement effects, combines scenes for color, brightness and movement, and reacts to music. The idea is inspired by [WLED](https://kno.wled.ge/); Uniglow is an independent project and not affiliated with it.

> **Experiment:** Uniglow was created as an experiment with [Claude Code](https://claude.com/claude-code). Use it at your own risk.

> **Early development:** the ESP32 sends a DMX signal, but **nobody has tried it with a real light yet**. The ESP32 cannot listen to real music yet. Linux can send through a uDMX USB adapter, tried with real lights and one adapter for about ten minutes.

## Status

| Feature | State |
|---|---|
| One DMX universe with 512 channels | works |
| Fixtures: dimmer, RGB, white/amber/UV, 8/16-bit pan/tilt, color wheel, gobo, shutter | works |
| Fixtures with up to 16 sections, for example LED bars | works |
| Channels with a fixed value, for example to choose the mode of a fixture | works |
| Up to five switches for fog, strobes and other special functions, see [Switches](#switches) | works; not tested with real devices |
| Groups of fixtures, in an order of your choice | works |
| Effects: color gradient; brightness as sine, triangle, ramp, pulse or chase; movements as circle, line, figure eight, rectangle, star, random path or through your own points | works |
| Scenes that control color, brightness, movement or several of them, for one or more groups. Several scenes run at the same time, see [Combine scenes](#combine-scenes). | works |
| Colors, brightness, movements and fades in time with the beat | works; with real music only on Linux |
| Reactions: speed follows the tempo, adjustable for each effect | works; with real music only on Linux |
| Automatic scene changes that fit the energy of the music, see [Automatic scene changes](#automatic-scene-changes) | works; recognizing songs was tested with mixes made by a computer, not at a real event |
| DMX output over RS485 | works on the ESP32: checked on one board without a light, see [Connect lights](#connect-lights) |
| Listening to real music: level, bands, beats and tempo | works on Linux through PulseAudio, PipeWire or directly with the sound card; the ESP32 is planned |
| Web interface: live view, scenes, fixtures, audio, DMX monitor | works on Linux and the ESP32 |
| ESP32 with its own Wi-Fi network | works, tested briefly on one board |
| Saving scenes, fixtures, groups, switches and settings | works on Linux and the ESP32 |
| DMX output through a uDMX USB adapter | works on Linux: checked with real lights and one adapter for about ten minutes, see [Connect lights to Linux](#connect-lights-to-linux) |
| Linux | works |
| Raspberry Pi and Docker | planned |
| Art-Net, sACN and other USB adapters | planned |

## Combine scenes

A scene says which properties it controls and for which groups or single fixtures. When you start it, it takes over exactly these. Everything else keeps running, so you can change the movement and keep the color.

- **The last one wins,** for each fixture and property. Only what changes is faded.
- **Partly active:** a scene that has lost some of its fixtures or properties to another one has a dashed button. Tap it to take everything back.
- **Choose a group** in the live view, and all buttons only act on that group.
- **Off** makes the light dark until you start a scene for the brightness. Without a color scene the light is white, without a movement the head stays in the center.
- **Music changes the speed** of effects, and scenes only in the [automatic mode](#automatic-scene-changes). For each effect, choose whether it runs on the beats, follows the tempo or ignores the music.

### Automatic scene changes

At the top of the live view, turn on **Automatic**, and Uniglow changes scenes for color, brightness and movement on its own. It is off at first, then only you change scenes.

Allow it for each scene with **Use automatically**, and choose the music that it fits: **calm**, **normal**, **strong** or several of them. Among the scenes that fit, Uniglow takes the one that has not been visible for the longest time. If none fits, it takes the closest one.

| Time since the last look | What changes |
|---|---|
| less than 1:30 minutes | no new look |
| 1:30 to 5 minutes | a new look as soon as Uniglow notices a new song |
| 5 minutes | a new look when the beat stops or returns, at the latest after 30 seconds |
| every minute in between | either the movement or the brightness, the color stays |
| the music becomes calmer or stronger | movement and brightness that no longer fit, after about 10 to 15 seconds and at most every 30 seconds |

You can change these times in the audio view.

- **A new song** is music after silence, another tempo that lasts for a while, or a different sound. This way, Uniglow also notices songs that a DJ blends with the same tempo.
- **It is a guess:** in computer-made mixes of 76 real songs, Uniglow noticed about three out of four transitions with the same tempo, on average half a minute after the middle of the blend. About every seven minutes, it took a different part of a song for a new one. If it misses a song, the longest time takes care of the change.
- **Sound change** in the audio view shows how much the last 40 seconds differ from the two minutes before. It needs almost two minutes of music first. Raise its limit if the look often changes within a song, lower it if Uniglow misses songs, or set it to 0 to ignore the sound.
- **Energy** in the audio view shows how powerful the music feels: calm up to 33 %, strong from 67 %. It rises with dense onsets and a strong bass, compared to the last five minutes. The volume does not matter, so it also works with inputs that keep the level constant. Calm music hardly ever counts as strong, even in its strongest moments. At the start, Uniglow needs a minute or two to know what is usual.
- **The three bars** next to the tempo show the level that Uniglow chooses scenes by right now. It only changes when the energy has been different for eight seconds.
- **Breaks and drops:** the light follows after some seconds, not exactly on the beat. You can turn this off in the audio view.
- **Single beats** never change a scene.
- **Silence:** the look stays, for example during an announcement.
- **Next look**, the arrow, changes everything at once, for example with a new song.
- **Keep a part** with the lock: the automation leaves the color, brightness or movement alone if you say so. It then also ignores scenes that control this part together with others.
- **Your own choice** stays for at least the shortest time. The automation never turns on a light whose brightness is **Off**, and never ends a blackout.

Scenes that you made before this feature existed are not used automatically until you allow it. Earlier versions had a range of tempos for each scene. It is gone, and these scenes fit all music until you choose something else.

Uniglow can store 64 scenes, 64 fixtures and 16 groups. Each [section](#fixtures-with-sections) counts as a fixture.

## Movements

You choose the center and the size of a movement in degrees, and Uniglow computes pan and tilt for each head. So a circle looks like a circle, and different heads draw the same shape.

- **Range of the head:** enter in the fixture how far pan and tilt turn in total, for example 540° and 270°. The manual of the light says it. Without the right values, shapes are distorted.
- **Center pan** counts from the middle of the pan range, **center tilt** from the pan axis: 0° points straight away from the base, 90° at a right angle to it. Uniglow assumes that the light points along the pan axis in the middle of the tilt range.
- **Around the pan axis:** a circle with a center tilt of 0° goes around the point straight above the base. Pan cannot turn on forever, so such a shape goes one round forwards and one back. This needs a pan range of 360° or more, a rectangle or an off-center shape up to 540°.
- **Next to the pan axis,** pan would have to turn around at once. Shapes that come too close get smaller, and small ones move onto the axis. The editor says so.
- **On a wall or ceiling,** a circle only looks round if the light hits it straight on. With a slanted center, it gets oval, like with a flashlight.
- **At the end of the range,** a head stops. With 180° of tilt, it does not get beyond 90°.
- **Your own points** are shares of the pan and tilt range instead, so they depend on the head.

Earlier versions stored the center and size of movements as shares of the range. These cannot be converted: such movements now start with a center tilt of 0° and a size of ±15°. Everything else stays.

The live view shows where each head points, seen along the pan axis: in the center, the light points straight away from the base, and the ring is the end of the tilt range. It is computed only from the pan and tilt values that are sent. Uniglow does not know where the head really is, for example while it still turns.

## Fixtures with sections

Some lights have parts that can be controlled separately, for example the four sections of an LED bar or the ring around a moving head. Patch such a light once and enter the number of its sections. Groups, scenes and effects then treat each section like a fixture, so a chase can run through the bar.

- **Channels:** choose the section for each channel, or let a template fill them in. Sections can differ from each other and have names.
- **Shared dimmer or shutter:** choose **All together** as the section. The dimmer follows the brightest section, and the others get darker with their own color channels. A section without a dimmer or colors of its own, for example a lamp with a color wheel, cannot do that: it lights up with the brightest one.
- **Effects:** choose for each effect whether every section counts separately or the whole fixture moves as one.

## Switches

Switches trigger special functions by hand, for example a fog machine or the strobe program of a light. You can create up to five of them. Their buttons are in the live view, right below the preview of the lights.

1. Add the device under **Fixtures** if it is not there yet. A fog machine needs no function: just enter its address and the number of its channels, and leave them unused.
2. Create a switch under **Fixtures** and choose its type:
   - **On/off switch:** stays on until you press it again.
   - **Push button:** is only on while you hold it.
3. Add the channels that it controls: choose the fixture and the channel, and enter the value that is sent while the switch is on. For several equal lights, **Add channel** suggests the same channel of the next one.

- **While it is off,** the channel does what it usually does. A channel without a function then sends 0. If the device needs another value, choose **Fixed value** for this channel in the fixture.
- **Several channels:** a switch can control up to 32 channels, also of different fixtures. If several switches use the same channel, the one that was switched on last counts.
- **Only switches:** scenes and groups do not list a fixture without functions.
- **Blackout** suppresses all switches. Those that are still on work again when it ends. The master dimmer does not affect them.
- **Only by hand:** scenes, the music and the automation never operate a switch.
- **Lost connection:** a push button goes off after about 1.5 seconds if the browser no longer reports that you hold it. An on/off switch stays on.
- **After a restart,** all switches are off.

> **Strobes:** the flash limit of Uniglow does not cover switches, see [Safety](#safety).

## Channels with a fixed value

Many lights choose their mode with a DMX channel, and only obey the other channels in the right one. Look up the value in the manual, open the fixture, choose **Fixed value** for this channel and enter it. A fixture can have up to 64 of these channels.

Uniglow always sends the value, even without a scene and during a blackout. Scenes cannot change it.

> **Strobe programs:** a fixed value can start a program in the light. The flash limit of Uniglow does not cover it, see [Safety](#safety).

## Install a release

### Debian, Ubuntu and Raspberry Pi OS

You need a PC, or a Raspberry Pi 3 or later with a 64-bit system. Add the repository of Uniglow once, then updates arrive with those of your system:

```sh
sudo wget -O /etc/apt/keyrings/uniglow.asc https://tschechniker.github.io/Uniglow/apt/uniglow.asc
sudo wget -O /etc/apt/sources.list.d/uniglow.sources https://tschechniker.github.io/Uniglow/apt/uniglow.sources
sudo apt update
sudo apt install uniglow
systemctl --user enable --now uniglow
```

Then open <http://localhost:8080>. See [Run as a service](#run-as-a-service) for the settings and for computers without a desktop.

The repository starts with the first release after 0.3.0 and offers the last five releases. To remove it, delete the two files.

### Other Linux systems

Download the files from the [releases page](https://github.com/tschechniker/Uniglow/releases). `SHA256SUMS` contains the checksums: `sha256sum --check --ignore-missing SHA256SUMS`.

Choose `x86_64` for PCs or `arm64` for 64-bit ARM, for example a Raspberry Pi 3 or later with a 64-bit system. The program needs no other packages.

```sh
tar -xzf uniglow-*-linux-x86_64.tar.gz
./uniglow-*-linux-x86_64/uniglow
```

Then open <http://localhost:8080>.

To control real lights, see [Connect lights to Linux](#connect-lights-to-linux).

### Run as a service

The Debian package installs Uniglow as a service of the user, not of the system. Only this way it can listen to the sound of your desktop. `systemctl --user enable --now uniglow` starts it now and at every login. Do this as the user who controls the lights, without `sudo`.

| What | Where |
|---|---|
| [Settings](#configuration-file) for all users | `/etc/uniglow/uniglow.conf`, at first without any effect |
| Your show | `~/.local/share/uniglow` |
| Messages | `journalctl --user -u uniglow` |
| Restart, for example after changing the settings | `systemctl --user restart uniglow` |

- **Without a desktop,** for example on a Raspberry Pi, Uniglow should start without a login: `sudo loginctl enable-linger $USER`. To [listen to a sound card](#without-a-sound-service), your user must also be in the group `audio`.
- **From other devices:** at first, only the computer itself can open the web interface. Set `listen = 0.0.0.0` in the settings to change that. Everyone in the network can then control Uniglow without a password.
- **Updates** never restart Uniglow, so that the lights stay on during a show. The new version runs after the next restart.
- **Removing the package** stops Uniglow. The shows of all users stay, even with `apt purge`.

The installation was only tested on Ubuntu 24.04, not on a Raspberry Pi.

### Install on the ESP32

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

Your show is kept, see [What the ESP32 saves](#what-the-esp32-saves).

**Arduino Nano ESP32:** before the first installation, connect the pins `B1` and `GND`, press the reset button and remove the connection. The board is then ready for esptool. Press reset again after writing. Erase the flash once with `esptool --chip esp32s3 erase-flash` before you write the image: Uniglow never overwrites data that it does not know, and Arduino may have left some. Uniglow replaces the bootloader of Arduino. To use Arduino sketches again, follow [Arduino's instructions](https://support.arduino.cc/hc/en-us/articles/9810414060188-Reset-the-Arduino-bootloader-on-the-Nano-ESP32).

Not tested yet: a real light, Android, three browsers at the same time and running for a long time.

### Connect to the ESP32

The ESP32 opens its own Wi-Fi network. It never joins another one, so you need neither a router nor the internet.

1. Connect your phone to the network `Uniglow-XXXX`. The last four characters differ from device to device. The password is `uniglow-light`.
2. If the phone warns that there is no internet, stay connected.
3. Open <http://192.168.4.1> in your browser. <http://uniglow/> can work as well, but not on phones that look up names over mobile data.

Up to four devices can connect, and three browsers can show live data at the same time.

> **Known password:** it is public, the same for all devices, and cannot be changed yet. Everyone within range can control the light.

### Connect lights

You need a module with a MAX485 and an XLR socket. Uniglow only sends, so DE and RE are always high.

This section describes the simplest setup, powered over the USB port of the board. The [build guide](docs/hardware/README.md) describes a complete device with its own 5 V input, and has a wiring diagram for each board.

| MAX485 | ESP32-S3-DevKitC-1 | Arduino Nano ESP32 | LOLIN S3 |
|---|---|---|---|
| VCC, DE and RE | `5V` | `VBUS`, only if powered over USB | the 5 V pin, check the label |
| GND | `GND` | `GND` | `GND` |
| DI, through 1 kΩ | GPIO21 | `D10` (GPIO21) | GPIO17 |
| RO | not connected | not connected | not connected |

> **Never connect RO:** it carries 5 V and can damage the ESP32.

**Clones of the DevKitC-1:** some label the pin `5Vin` and do not supply 5 V there from USB. The module then has no power. Use the [build guide](docs/hardware/README.md) for these boards.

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

### Connect lights to Linux

You need a uDMX adapter by anyma or a clone. Uniglow finds these, and only on Linux, not with the ESP32:

| USB numbers | Adapter |
|---|---|
| `16c0:05dc` | with the product name `uDMX`, because many other devices use the same numbers |
| `03eb:8888` | the clone D512 by AVLdiy, not tested |

The Debian package allows Uniglow to use the adapter. With the archive or your own build, do it once yourself. The file is next to the program in the release, and in `scripts` in this repository:

```sh
sudo cp 60-uniglow-udmx.rules /etc/udev/rules.d/
sudo udevadm control --reload
```

Then plug the adapter in again. The rule allows all users of the computer to use every device with these numbers.

| `--dmx` | Meaning |
|---|---|
| `auto` | default: uses the adapter as soon as one is connected, until then the output is simulated |
| `udmx` | reports a fault if there is no adapter |
| `simulated` | never sends to real lights |

- **Unplugged:** Uniglow reports a fault and continues when the adapter is back.
- **Speed:** the adapter needs at least 40 ms for all 512 channels, and sometimes several times as long. Uniglow only sends the channels up to the last light, in blocks of 32. So give your lights low addresses without big gaps, then the light fades smoothly.
- **At the end,** Uniglow sets all channels to 0. If it crashes or is killed, the adapter keeps repeating the last values: unplug it to stop them.
- **One program at a time:** Uniglow reports a fault while another program uses the adapter.
- **Short break:** according to its source code, the firmware sends a break of 88 µs. The standard asks for at least 92 µs, so a few lights may not react.

### What the ESP32 saves

| What | When |
|---|---|
| Scenes, fixtures, groups, switches and settings | at once, before the browser shows "Saved" |
| Running scenes, master dimmer, speed, blackout and the automatic mode | 10 seconds after somebody last changed one of them. Scenes that the automation has chosen do not count. |

If the power fails while Uniglow saves, you find either the old or the new version of a scene after the restart, never a damaged one.

The show has its own area in the flash. It depends on how you install a new version whether it is kept:

| Installation | Show |
|---|---|
| `esptool write-flash 0x0 ...-full.bin` | kept |
| `esptool write-flash 0x10000 ...-app.bin` | kept |
| `pio run -t upload` | kept |
| `esptool erase-flash`, or writing with the option `--erase-all` | **lost** |
| `pio run -t erase` | **lost** |

If the show cannot be read, or if an older or newer version of Uniglow has saved it in another format, the sample show runs. The web interface then says that nothing is saved, and the saved show stays as it is. This is the case for shows from version 0.2.0 and older. To start again with an empty storage, erase only the show:

```sh
esptool --chip esp32s3 erase-region 0x610000 0x200000
```

## Build it yourself

You need Linux, a C++17 compiler and [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html). No hardware is required.

```sh
pio run -e native
.pio/build/native/uniglow
```

Then open <http://localhost:8080>. On the first start, Uniglow creates two RGB spots, two moving heads, a group for each and nine scenes. At first, the music is simulated: you set its tempo and level in the audio view.

Uniglow saves everything you change in `~/.local/share/uniglow`, or in `$XDG_DATA_HOME/uniglow` if that variable is set. Damaged files are kept as `*.broken`.

| Option | Meaning |
|---|---|
| `--port N` | port of the web interface, default 8080 |
| `--data DIR` | another data directory |
| `--dmx OUTPUT` | `auto`, `udmx` or `simulated`, see [Connect lights to Linux](#connect-lights-to-linux) |
| `--listen ADDRESS` | also reachable from the network, for example `0.0.0.0` |
| `--allow-host NAME` | also answer to this host name, for example behind a DNS name |
| `--config FILE` | another [configuration file](#configuration-file) |
| `--help` | all options |

> **No password:** by default, only your own computer can reach Uniglow. With `--listen`, everyone in the network can control it. Never make it reachable from the internet.

### Configuration file

On Linux, Uniglow reads its options from a file at the start. It takes the first one that exists:

1. `~/.config/uniglow/uniglow.conf`, or `$XDG_CONFIG_HOME/uniglow/uniglow.conf` if that variable is set
2. `/etc/uniglow/uniglow.conf`, for all users of the computer

The two are never combined: with a file of your own, the one in `/etc` has no effect. With `--config`, Uniglow reads only the file you name. You create the files yourself, or the Debian package installs the one in `/etc`. Uniglow never changes them. Without a file, the defaults apply.

```ini
# Everyone in the network can control Uniglow without a password.
listen = 0.0.0.0
port = 8080
allow-host = stage.example
allow-host = light.example
dmx = udmx
data = /srv/uniglow
```

- **Names:** the same as the options above without `--`: `port`, `data`, `dmx`, `listen`, `allow-host` and, for development, `web`.
- **Format:** one setting per line, without quotation marks. Comments need a line of their own that starts with `#`. Directories need a full path, `~` does not work.
- **Command line:** options there replace those in the file. A single `--allow-host` replaces all host names in the file.
- **Mistakes:** Uniglow does not start and names the line.

### Listen to music

Choose the music source in the audio view. Uniglow finds everything that PipeWire or PulseAudio offer:

- **External input:** a line input, a microphone or a USB sound card. Set its recording level, and whether it uses the line input or the microphone, in the sound settings of your system.
- **Sound of this computer:** everything that goes to one of its outputs, for example from a browser or a music player.
- **Simulation:** no sound at all, you set the tempo yourself.

The level shows how loud the source really is. Bass, mids and treble adapt to it, so quiet and loud sources look alike.

Uniglow needs about four to eight seconds to find the tempo, also when a new song starts. Music with quiet drums can take longer. It then predicts the beats, so that the light changes on them and not after them. While the music has no clear beat, for example in a break, the last certain tempo stays; you can set how certain a tempo must be. After about two seconds of silence, and until a tempo is found, effects run at the base speed. The tempo is always between 80 and 160 BPM: slower music counts twice, and faster music half.

Uniglow keeps listening to the source you have chosen, also after a restart. If the source is unplugged, the light continues at the base speed until it is back. The sound is only analyzed in memory, never saved or transmitted.

The sound service must run for the same user as Uniglow. If its socket is somewhere else, for example in a container, set `PULSE_SERVER=unix:/path/to/socket`. Services on other computers are not supported.

#### Without a sound service

On a computer without PipeWire and PulseAudio, for example a Raspberry Pi without a desktop, Uniglow listens to the sound cards directly. No other software is needed.

- **Only inputs:** the sound of the computer itself needs a sound service.
- **Access:** your user must be allowed to use the sound cards. On most systems, this command and a new login are enough: `sudo usermod -aG audio $USER`
- **One program at a time:** if another program records from the device, Uniglow waits until it is free. As soon as a sound service starts, Uniglow lets go of the device and offers the sources of the service instead. Choose yours again then.
- **Recording level:** Uniglow does not change it, or which input of the card is used. Set both with `alsamixer`, for example.

### Console demo

```sh
.pio/build/native/uniglow --demo
```

Within 40 seconds, the demo changes the color, the brightness and the movement in turn, with a tempo change and a pause in the music:

```text
   8.0 s  Ocean  Full    Circle         120 BPM  beat  16  speed 1.00x
  DMX 135  62 116 219 255 255 ...
```

Use `--fast` to skip the waiting and `--seconds N` to change the length.

## Build the firmware

Use the name of your board: `esp32s3_n16r8`, `lolin_s3` or `arduino_nano_esp32`. The Arduino Nano ESP32 needs the [preparation above](#install-on-the-esp32) before the first upload.

```sh
pio run -e esp32s3_n16r8
pio run -e esp32s3_n16r8 -t upload -t monitor
```

The large buffers are in PSRAM. This keeps the internal memory free for Wi-Fi, DMX output and, later, audio. The program runs from PSRAM as well, so that the light continues while the flash is written. Every ten seconds, it logs the free memory, the longest time and the longest delay of a frame, and the number of late frames. It also logs how many DMX frames were sent, repeated and late.

The DMX self-test reads the signal back on the board, without a cable or a light. It checks the start code, length and content of every frame and measures the timing. It only exists for the ESP32-S3-DevKitC-1:

```sh
pio run -e esp32s3_n16r8_selftest -t upload -t monitor
```

Every ten seconds, it logs `PASS` or `FAIL`. Disconnect the lights before, because it sends test images for ten seconds. Then install the normal firmware again.

After changes to `sdkconfig.defaults`, delete the files `sdkconfig.<board>` before the next build.

## How it works

```text
audio input -> analysis -> features -> reaction rules
                                             |
                                             v
                                  scenes and effects -> fixtures -> DMX output
```

- `lib/core` contains all lighting logic as portable C++17. It does not know any platform and receives the time as a parameter, which makes it fully testable on a PC.
- `web` is the interface in plain HTML, CSS and JavaScript. `scripts/embed_web.py` compresses it, checks that it stays below 100 KB, and builds it into the program.
- `src/platform` connects the core to the ESP32 and to Linux. Both use the same web server in `src/platform/sockets`.
- Effects work with capabilities such as "RGB" or "pan/tilt" instead of channel numbers.
- Movements are computed as directions in degrees, and turned into pan and tilt with the range of each head.
- Effects run on a continuous phase. The speed can change at any time without a jump in light or movement.
- Effects can also follow the beat: each color, brightness wave, step of a chase, round of a movement or fade takes a chosen number of beats and ends on one. With your own points, the head reaches each point on a beat.
- An effect can be spread across the fixtures, for example in a row or from the center. Spreads and chases use the order of the groups and of the fixtures in them.

### Safety

Color and brightness effects are limited to three flashes per second by default. If both act on the same fixture, each gets half of the limit, even if they come from two scenes. Effects never use the strobe channels of fixtures, because the limit does not cover them. Two things are not checked and can start a strobe program in the light: channels with a [fixed value](#channels-with-a-fixed-value) and [switches](#switches). Switches are a deliberate exception, because only a person can operate them, and a blackout stops them. This reduces the risk for people with photosensitive epilepsy, but does not remove it.

## Development

```sh
git config core.hooksPath scripts   # once: check commit messages
pio test -e native                  # unit tests
pio run -e native                   # build the program
test/integration/run.py             # tests of the running program
test/embed_web/run.py               # tests of the script that embeds the web files
test/storage/run.py                 # tests of the storage, with ESP-IDF also for the ESP32
test/udmx/run.py                    # tests of the uDMX adapter, with a simulated kernel
test/apt/run.py                     # tests of the APT repository, with a key made for the test
test/debian/run.py                  # tests of the Debian package, needs "pio run -e linux_release"
test/commit-msg/run.sh              # tests of the commit message check
test/hardware/run.py                # compares the wiring diagrams with the pins of the firmware
test/release/run.py                 # tests of the version rules, needs git-cliff for all of them
```

To work on the web interface, let Uniglow read the files directly. Changes are visible after reloading the page, without a build:

```sh
.pio/build/native/uniglow --web web --data /tmp/uniglow-dev
```

- Commits follow [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/), branches follow [Conventional Branch](https://conventional-branch.github.io/).
- Changes reach `main` only through pull requests.
- Uniglow avoids external dependencies. Read [DEPENDENCIES.md](DEPENDENCIES.md) before adding one.
- The full project rules are in [CLAUDE.md](CLAUDE.md) (in German).

### Releases

The maintainer starts a release under **Actions > Release > Run workflow** on `main`. The CI does the rest:

1. It derives the version from the commits since the last release. `feat` raises the second number, `fix`, `perf`, `refactor` and `revert` raise the third. Breaking changes raise the first number, or the second one before 1.0. Other types alone do not lead to a release.
2. It runs all tests, builds all files and checks the firmware for known vulnerabilities.
3. Only if everything passes, it commits the version to `main`, creates the tag and publishes the release with a changelog.

### Security checks

| Check | Covers | When |
|---|---|---|
| esp-idf-sbom | known vulnerabilities (CVEs) in ESP-IDF and its components | pull requests, `main`, releases, weekly |
| Dependency review | known vulnerabilities in newly added dependencies | pull requests |
| CodeQL | weaknesses in our own code, except the ESP32 code | pull requests, `main`, weekly |

If a CVE does not affect Uniglow, add an [OpenVEX](https://github.com/openvex/spec) statement with the reason to `.github/cve-exceptions.json`:

```json
{
  "vulnerability": { "name": "CVE-2026-00000" },
  "products": [{ "identifiers": { "cpe23": "<CPE from the report>" } }],
  "status": "not_affected",
  "justification": "vulnerable_code_not_in_execute_path",
  "impact_statement": "<why Uniglow is not affected>"
}
```

## License

[GPL-3.0-or-later](LICENSE)

The beat detection is based on [BTrack](https://github.com/adamstark/BTrack) by Adam Stark, Matthew Davies and Mark Plumbley, see [DEPENDENCIES.md](DEPENDENCIES.md).

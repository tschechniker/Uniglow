# Uniglow

<img src="web/firefly.svg" alt="The Uniglow mascot, a waving firefly with a glowing tail" width="120" align="right">

**Control all your DMX lights in time with the music:** spots, LED bars, moving heads and more. Uniglow runs on an ESP32 or on Linux. It needs no cloud, no account and no app: the interface opens in the browser of your phone, tablet or computer.

[Install](#install) · [Documentation](#documentation) · [What works](#what-works) · [Releases](https://github.com/tschechniker/Uniglow/releases)

<picture>
  <source media="(prefers-reduced-motion: reduce)" srcset="docs/images/live.png">
  <img src="docs/images/live-animation.png" alt="The live view: ten lights change between blue and turquoise, four of them move in circles. Below are buttons for color, brightness, movement and beam.">
</picture>

*The live view with an example show and simulated music.*

> **Early development:** the ESP32 has only been tried with real lights on one board, and it cannot listen to real music yet. Linux has only been tried with one uDMX USB adapter. Both ran for an hour without a break. Uniglow was created as an experiment with [Claude Code](https://claude.com/claude-code). Use it at your own risk.

## What you can do

<table>
  <tr>
    <td width="50%" valign="top">
      <h3>Combine scenes</h3>
      <p>Color, brightness, movement and beam are separate. Change the movement and keep the color, for all lights or only for one group.</p>
      <img src="docs/images/scenes.png" alt="Buttons for scenes, sorted by color, brightness and movement. Ocean, Wave and Circle are active.">
      <p><a href="docs/usage.md#combine-scenes">More about scenes</a></p>
    </td>
    <td width="50%" valign="top">
      <h3>Move the light</h3>
      <p>For every light with pan and tilt: choose a circle, line, figure eight, rectangle, star, random path or your own points. Different moving heads draw the same shape.</p>
      <img src="docs/images/movement.png" alt="The editor for movements with a preview of a star and sliders for its position.">
      <p><a href="docs/usage.md#movements">More about movements</a></p>
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>Follow the music</h3>
      <p>Uniglow finds the tempo and predicts the beats, so that the light changes on them. The sound is never saved or transmitted. Real music works only on Linux for now.</p>
      <img src="docs/images/music.png" alt="The music analysis shows 120 BPM and bars for level, bass, mids, treble and energy.">
      <p><a href="docs/music.md#listen-to-music">More about music</a></p>
    </td>
    <td valign="top">
      <h3>Let it run on its own</h3>
      <p>Uniglow can choose scenes that fit the energy of the music, and a new look for a new song. You decide which scenes it may use and when.</p>
      <img src="docs/images/automatic.png" alt="The settings of a scene: use automatically, for strong music.">
      <p><a href="docs/music.md#automatic-scene-changes">More about automatic scene changes</a></p>
    </td>
  </tr>
  <tr>
    <td valign="top">
      <h3>Find your lights</h3>
      <p>Search for the model, and Uniglow knows its channels. The list has about 1000 lights from QLC+. For others, start with a general template or say what each channel does.</p>
      <img src="docs/images/light-search.png" alt="The search for a light with the text par 64 and the lights found, each with its manufacturer and number of channels.">
      <p>More about <a href="docs/usage.md#add-a-light">adding a light</a>, <a href="docs/usage.md#fixtures-with-sections">fixtures with sections</a> and <a href="docs/usage.md#zoom-focus-prism-and-other-beam-functions">zoom, focus and prism</a></p>
    </td>
    <td valign="top">
      <h3>See what is sent</h3>
      <p>The DMX monitor shows all 512 channels live, and which light uses them. So you can find mistakes without extra tools.</p>
      <img src="docs/images/dmx.png" alt="The DMX monitor with the values of the channels.">
    </td>
  </tr>
</table>

### Made for the phone

<p>
  <img src="docs/images/phone-live.png" alt="The live view on a phone, with automatic scene changes turned on" width="32%">
  <img src="docs/images/phone-scenes.png" alt="The buttons for scenes on a phone" width="32%">
  <img src="docs/images/phone-editor.png" alt="The editor for movements on a phone" width="32%">
</p>

The interface is available in English and German, with dark and light colors.

## Install

| You have | You need for real lights | Instructions |
|---|---|---|
| a PC with Linux, or a Raspberry Pi 3 or later with a 64-bit system | a uDMX USB adapter | [Linux](docs/linux.md) |
| an ESP32-S3-DevKitC-1 N16R8, LOLIN S3 or Arduino Nano ESP32 | an RS485 module and an XLR socket | [ESP32](docs/esp32.md) |

**Try it without any lights:** on Debian and Ubuntu, these commands install Uniglow. It starts with an example show and simulated music.

```sh
sudo wget -O /etc/apt/keyrings/uniglow.asc https://tschechniker.github.io/Uniglow/apt/uniglow.asc
sudo wget -O /etc/apt/sources.list.d/uniglow.sources https://tschechniker.github.io/Uniglow/apt/uniglow.sources
sudo apt update
sudo apt install uniglow
systemctl --user enable --now uniglow
```

Then open <http://localhost:8080>.

> **No password:** on Linux, only your own computer can open the interface at first. On the ESP32, the Wi-Fi password is public, so everyone within range can control the light.

## What works

| Feature | Linux | ESP32 |
|---|---|---|
| Scenes, effects, groups, [switches](docs/usage.md#switches) and the web interface | works | works, tested briefly on one board |
| DMX output, one universe with 512 channels | through a [uDMX USB adapter](docs/linux.md#connect-lights-to-linux), tested with one adapter, also for an hour without a break | over [RS485](docs/esp32.md#connect-lights), tested with lights on one board, also for an hour without a break |
| Listening to real music | through PipeWire, PulseAudio or directly with the sound card | planned |
| Automatic scene changes | works, tested with mixes made by a computer, not at a real event | only with simulated music |
| Installation | tested on Ubuntu 24.04, not on a Raspberry Pi | the LOLIN S3 and the Arduino Nano ESP32 were not tested on a real board |

Uniglow controls dimmers, RGB, CMY, white, amber and UV, pan and tilt with 8 or 16 bits, color wheels, color temperature, shutters, gobos with rotation, prisms, zoom, focus, iris and frost. Docker, Art-Net, sACN and other USB adapters are planned.

> **Flashing light:** effects are limited to three flashes per second by default. This reduces the risk for people with photosensitive epilepsy, but does not remove it. Switches and channels with a fixed value are not limited, see [Safety](docs/usage.md#safety).

## Documentation

- [Use Uniglow](docs/usage.md): scenes, movements, fixtures, switches and safety
- [Set up with an AI](docs/usage.md#set-up-with-an-ai) that writes your lights and first scenes
- [Music and automatic scene changes](docs/music.md)
- [The format of a show](docs/show-format.md) for export and import
- [Uniglow on Linux](docs/linux.md): installation, service, USB adapter and options
- [Uniglow on the ESP32](docs/esp32.md): installation, Wi-Fi, wiring and storage
- [Build guide](docs/hardware/README.md) for a complete device with an ESP32
- [Development](docs/development.md): build, tests, architecture and releases

Questions, bugs and ideas are welcome as an [issue](https://github.com/tschechniker/Uniglow/issues). Before you change code, read [Development](docs/development.md).

## License

[GPL-3.0-or-later](LICENSE)

The idea is inspired by [WLED](https://kno.wled.ge/). Uniglow is an independent project and not affiliated with it. The beat detection is based on [BTrack](https://github.com/adamstark/BTrack) by Adam Stark, Matthew Davies and Mark Plumbley, see [DEPENDENCIES.md](DEPENDENCIES.md).

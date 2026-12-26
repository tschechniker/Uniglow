# Uniglow

Uniglow is an open-source controller for DMX lighting, including moving heads. It computes light and movement effects, crossfades between scenes and reacts to music. The idea is inspired by [WLED](https://kno.wled.ge/); Uniglow is an independent project and not affiliated with it.

> **Early development:** the lighting core works and is tested, but **Uniglow cannot control real lights yet**. Music and DMX output are simulated.

## Status

| Feature | State |
|---|---|
| One DMX universe with 512 channels | works |
| Fixtures: dimmer, RGB, white/amber/UV, 8/16-bit pan/tilt, color wheel, gobo, shutter | works |
| Effects: color gradient, circle movement | works |
| Scenes with crossfade | works |
| Reactions: speed follows the tempo, scene changes after a number of beats | works, with simulated music |
| DMX output over RS485 | planned |
| Analysis of a line input | planned |
| Web interface | planned |
| Linux, Raspberry Pi and Docker | planned, a console demo exists |
| Art-Net, sACN and USB DMX | planned |

## Try the demo

You need Linux, a C++17 compiler and [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html). No hardware is required.

```sh
pio run -e native
.pio/build/native/uniglow --demo
```

Within 40 seconds, the demo shows four scene changes, a tempo change and a pause in the music:

```text
   8.0 s  Ocean      (fade)   120 BPM  beat  16  speed 1.00x
  DMX 135  62 116 219 255 255 ...
```

Use `--fast` to skip the waiting and `--seconds N` to change the length.

## Build the firmware

The target board is the ESP32-S3-DevKitC-1 with at least 8 MB of flash.

```sh
pio run -e esp32s3
pio run -e esp32s3 -t upload -t monitor
```

For now, the firmware runs the demo show and only logs its state. It has been built, but not yet tested on a real board.

## How it works

```text
audio input -> analysis -> features -> reaction rules
                                             |
                                             v
                                  scenes and effects -> fixtures -> DMX output
```

- `lib/core` contains all lighting logic as portable C++17. It does not know any platform and receives the time as a parameter, which makes it fully testable on a PC.
- `src/platform` connects the core to the ESP32 and to Linux.
- Effects work with capabilities such as "RGB" or "pan/tilt" instead of channel numbers.
- Effects run on a continuous phase. The speed can change at any time without a jump in light or movement.

### Safety

Color effects are limited to three flashes per second by default. Fixture strobe channels are not supported until the same limit covers them. This reduces the risk for people with photosensitive epilepsy, but does not remove it.

## Development

```sh
git config core.hooksPath scripts   # once: check commit messages
pio test -e native                  # unit tests
test/commit-msg/run.sh              # tests of the commit message check
```

- Commits follow [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/), branches follow [Conventional Branch](https://conventional-branch.github.io/).
- Changes reach `main` only through pull requests.
- Uniglow avoids external dependencies. Read [DEPENDENCIES.md](DEPENDENCIES.md) before adding one.
- The full project rules are in [CLAUDE.md](CLAUDE.md) (in German).

## License

[GPL-3.0-or-later](LICENSE)

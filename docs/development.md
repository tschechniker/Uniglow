# Development

## Build it yourself

You need Linux, a C++17 compiler and [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html). No hardware is required.

```sh
pio run -e native
.pio/build/native/uniglow
```

Then open <http://localhost:8080>. On the first start, Uniglow creates two RGB spots, two moving heads, a group for each and 24 scenes. At first, the music is simulated: you set its tempo and level in the audio view.

The [options](linux.md#options) are the same as in a release.

## Console demo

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

Use the name of your board: `esp32s3_n16r8`, `lolin_s3` or `arduino_nano_esp32`. The Arduino Nano ESP32 needs the [preparation for the installation](esp32.md#install-on-the-esp32) before the first upload.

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

To test updates over Wi-Fi without a board, let a file receive the firmware. Only this build can do that, releases cannot. Uniglow ends instead of restarting:

```sh
UNIGLOW_SIMULATED_FIRMWARE=/tmp/firmware.bin .pio/build/native/uniglow
```

After changes to `sdkconfig.defaults`, delete the files `sdkconfig.<board>` before the next build.

## How it works

```text
audio input -> analysis -> features -> reaction rules
                                             |
                                             v
                                  scenes and effects -> fixtures -> DMX output
```

- `lib/core` contains all lighting logic as portable C++17. It does not know any platform and receives the time as a parameter, which makes it fully testable on a PC.
- `web` is the interface in plain HTML, CSS and JavaScript. `scripts/embed_web.py` compresses it, leaves out lines that only hold a comment, checks that it stays below 100 KB, and builds it into the program.
- `skills/uniglow-setup` is the instruction for AI apps that write a show. The same script builds it into the interface, and releases contain it as a ZIP file. After changes to the [format of a show](show-format.md), update it too.
- `library` contains lights from QLC+ that the interface offers when you add a light. `scripts/import_fixtures.py` creates it, see [its README](../library/README.md). It has its own limit of 60 KB, and the interface only loads it for the search.
- `src/platform` connects the core to the ESP32 and to Linux. Both use the same web server in `src/platform/sockets`.
- Effects work with capabilities such as "RGB" or "pan/tilt" instead of channel numbers.
- Movements are computed as directions in degrees, and turned into pan and tilt with the range of each head.
- Effects run on a continuous phase. The speed can change at any time without a jump in light or movement.
- Effects can also follow the beat: each color, brightness wave, step of a chase, round of a movement or fade takes a chosen number of beats and ends on one. With your own points, the head reaches each point on a beat.
- An effect can be spread across the fixtures, for example in a row or from the center. Spreads and chases use the order of the groups and of the fixtures in them.

## Tests and rules

```sh
git config core.hooksPath scripts   # once: check commit messages
pio test -e native                  # unit tests
pio run -e native                   # build the program
test/integration/run.py             # tests of the running program
test/web/run.py                     # tests of export, import, updates and the search for a light, needs Firefox
test/skill/run.py                   # compares the skill for AI apps with the program
test/library/run.py                 # tests of the fixture library and its import
test/embed_web/run.py               # tests of the script that embeds the web files
test/storage/run.py                 # tests of the storage, with ESP-IDF also for the ESP32
test/udmx/run.py                    # tests of the uDMX adapter, with a simulated kernel
test/apt/run.py                     # tests of the APT repository, with a key made for the test
test/debian/run.py                  # tests of the Debian package, needs "pio run -e linux_release"
test/commit-msg/run.sh              # tests of the commit message check
test/docs/run.py                    # checks the links and pictures of the documentation
test/hardware/run.py                # compares the wiring diagrams with the pins of the firmware
test/release/run.py                 # tests of the version rules, needs git-cliff for all of them
```

To work on the web interface, let Uniglow read the files directly. Changes are visible after reloading the page, without a build. Only the instruction for AI apps and the list of lights are missing then, because the build creates them:

```sh
.pio/build/native/uniglow --web web --data /tmp/uniglow-dev
```

- Commits follow [Conventional Commits](https://www.conventionalcommits.org/en/v1.0.0/), branches follow [Conventional Branch](https://conventional-branch.github.io/).
- Changes reach `main` only through pull requests.
- Uniglow avoids external dependencies. Read [DEPENDENCIES.md](../DEPENDENCIES.md) before adding one.
- The full project rules are in [CLAUDE.md](../CLAUDE.md) (in German).

## Pictures of the interface

After visible changes to the web interface, create the pictures in `docs/images` again. The script starts Uniglow with an example show and simulated music, and takes the pictures with an installed Firefox. It never sends to real lights.

```sh
pio run -e native
scripts/screenshots.py
```

## Releases

The maintainer starts a release under **Actions > Release > Run workflow** on `main`. The CI does the rest:

1. It derives the version from the commits since the last release. `feat` raises the second number, `fix`, `perf`, `refactor` and `revert` raise the third. Breaking changes raise the first number, or the second one before 1.0. Other types alone do not lead to a release.
2. It runs all tests, builds all files and checks the firmware for known vulnerabilities.
3. Only if everything passes, it commits the version to `main`, creates the tag and publishes the release with a changelog.

## Security checks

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

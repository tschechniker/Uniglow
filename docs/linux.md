# Uniglow on Linux

Install Uniglow on a PC or a Raspberry Pi, and connect lights with a USB adapter.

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

## Run as a service

The Debian package installs Uniglow as a service of the user, not of the system. Only this way it can listen to the sound of your desktop. `systemctl --user enable --now uniglow` starts it now and at every login. Do this as the user who controls the lights, without `sudo`.

| What | Where |
|---|---|
| [Settings](#configuration-file) for all users | `/etc/uniglow/uniglow.conf`, at first without any effect |
| Your show | `~/.local/share/uniglow` |
| Messages | `journalctl --user -u uniglow` |
| Restart, for example after changing the settings | `systemctl --user restart uniglow` |

- **Without a desktop,** for example on a Raspberry Pi, Uniglow should start without a login: `sudo loginctl enable-linger $USER`. To [listen to a sound card](music.md#without-a-sound-service), your user must also be in the group `audio`.
- **From other devices:** at first, only the computer itself can open the web interface. Set `listen = 0.0.0.0` in the settings to change that. Everyone in the network can then control Uniglow without a password.
- **Updates** never restart Uniglow, so that the lights stay on during a show. The new version runs after the next restart.
- **Removing the package** stops Uniglow. The shows of all users stay, even with `apt purge`.

The installation was only tested on Ubuntu 24.04, not on a Raspberry Pi.

## Connect lights to Linux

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
- **Running for a long time:** one computer with one adapter ran for an hour without a fault or a pause in the output.

## Options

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

## Configuration file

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

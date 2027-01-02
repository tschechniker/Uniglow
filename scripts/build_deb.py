#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds the Debian package from the statically linked Linux program.

Usage: scripts/build_deb.py PROGRAM OUTPUT_DIRECTORY [VERSION]

The version is that of the source code by default. The architecture follows from
the program. Needs dpkg-deb and binutils, and otherwise only the Python standard
library. Prints the path of the package.
"""

import json
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
PACKAGING = ROOT / "packaging/debian"
ARCHITECTURES = {62: "amd64", 183: "arm64"}  # by the machine in the ELF header
CONFIG = "etc/uniglow/uniglow.conf"
FILES = {
    PACKAGING / "uniglow.conf": CONFIG,
    PACKAGING / "uniglow.service": "usr/lib/systemd/user/uniglow.service",
    PACKAGING / "copyright": "usr/share/doc/uniglow/copyright",
    ROOT / "library/AUTHORS": "usr/share/doc/uniglow/AUTHORS.library",
    ROOT / "scripts/60-uniglow-udmx.rules": "usr/lib/udev/rules.d/60-uniglow-udmx.rules",
}


def architecture(program):
    with open(program, "rb") as file:
        header = file.read(20)
    machine = int.from_bytes(header[18:20], "little")
    if header[:4] != b"\x7fELF" or machine not in ARCHITECTURES:
        sys.exit(f"build_deb: {program} is not a program for {' or '.join(ARCHITECTURES.values())}")
    segments = subprocess.run(["readelf", "--program-headers", "--wide", program],
                              check=True, capture_output=True, text=True).stdout
    # The package names no libraries that it depends on.
    if "INTERP" in segments:
        sys.exit(f"build_deb: {program} is not linked statically, use the environment linux_release")
    return ARCHITECTURES[machine]


def install(source, target, mode=0o644):
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, target)
    target.chmod(mode)


def build(program, output, version):
    arch = architecture(program)
    with tempfile.TemporaryDirectory() as directory:
        root = pathlib.Path(directory) / "package"
        for source, target in FILES.items():
            install(source, root / target)
        install(program, root / "usr/bin/uniglow", 0o755)
        subprocess.run(["strip", root / "usr/bin/uniglow"], check=True)
        size = sum(file.stat().st_size for file in root.rglob("*") if file.is_file())

        control = root / "DEBIAN"
        for name in ("postinst", "prerm", "postrm"):
            install(PACKAGING / name, control / name, 0o755)
        text = (PACKAGING / "control").read_text(encoding="utf-8")
        for name, value in (("VERSION", version), ("ARCHITECTURE", arch), ("SIZE", size // 1024 + 1)):
            text = text.replace(f"@{name}@", str(value))
        (control / "control").write_text(text, encoding="utf-8")
        # Keeps the changes of the user during updates.
        (control / "conffiles").write_text(f"/{CONFIG}\n", encoding="utf-8")
        for path in (root, *root.rglob("*")):
            if path.is_dir():
                path.chmod(0o755)
        for name in ("control", "conffiles"):
            (control / name).chmod(0o644)

        output.mkdir(parents=True, exist_ok=True)
        package = output / f"uniglow_{version}_{arch}.deb"
        # Ubuntu compresses with zstd by default, which older versions of Debian cannot read.
        subprocess.run(["dpkg-deb", "--root-owner-group", "-Zxz", "--build", root, package],
                       check=True, stdout=subprocess.DEVNULL)
    return package


def main(arguments):
    if len(arguments) not in (2, 3):
        sys.exit("usage: build_deb.py PROGRAM OUTPUT_DIRECTORY [VERSION]")
    version = (arguments[2] if len(arguments) == 3
               else json.loads((ROOT / "lib/core/library.json").read_text())["version"])
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        sys.exit(f"build_deb: '{version}' is not a version like 1.2.3")
    print(build(pathlib.Path(arguments[0]), pathlib.Path(arguments[1]), version))


if __name__ == "__main__":
    main(sys.argv[1:])

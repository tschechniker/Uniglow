#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes a version into all places in the source code that contain it.

Used by the release workflow. Uses only the Python standard library.

Usage: scripts/set_version.py <major.minor.patch> [project directory]
"""

import pathlib
import re
import sys

NUMBER = r"(?:0|[1-9][0-9]*)"
VERSION = re.compile(rf"{NUMBER}\.{NUMBER}\.{NUMBER}")
# Each pattern matches exactly once. Group 1 is the text before the version,
# group 2 the text after it.
PLACES = {
    "lib/core/src/version.cpp":
        re.compile(r'(const char\* version\(\) \{ return ")[^"]*("; \})'),
    "lib/core/library.json":
        re.compile(r'(\n  "version": ")[^"]*(")'),
}


def main(arguments):
    if len(arguments) not in (1, 2):
        sys.exit("usage: set_version.py <major.minor.patch> [project directory]")
    version = arguments[0]
    if not VERSION.fullmatch(version):
        sys.exit(f"set_version: '{version}' is not a version like 1.2.3")
    root = (pathlib.Path(arguments[1]) if len(arguments) == 2
            else pathlib.Path(__file__).resolve().parents[1])

    # Check all files before writing the first one.
    changed = {}
    for name, pattern in PLACES.items():
        path = root / name
        text, count = pattern.subn(rf"\g<1>{version}\g<2>", path.read_text(encoding="utf-8"))
        if count != 1:
            sys.exit(f"set_version: expected one version in {name}, found {count}")
        changed[path] = text
    for path, text in changed.items():
        path.write_text(text, encoding="utf-8")


if __name__ == "__main__":
    main(sys.argv[1:])

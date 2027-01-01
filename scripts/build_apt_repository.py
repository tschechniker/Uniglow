#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Builds a signed APT repository from Debian packages of Uniglow.

Usage: scripts/build_apt_repository.py PACKAGE_DIRECTORY OUTPUT_DIRECTORY [PUBLIC_KEY]

The environment variable UNIGLOW_APT_KEY contains the private key as text. It
must belong to the public key, which is packaging/apt/uniglow.asc by default.
Needs dpkg-deb and gpg, and otherwise only the Python standard library.
"""

import email.utils
import gzip
import hashlib
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

PACKAGING = pathlib.Path(__file__).resolve().parents[1] / "packaging/apt"
ARCHITECTURES = ("amd64", "arm64")
PACKAGE = re.compile(rf"uniglow_([0-9]+\.[0-9]+\.[0-9]+)_({'|'.join(ARCHITECTURES)})\.deb")
POOL = "pool/main/u/uniglow"


def run(*command, **options):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)
    if result.returncode != 0:
        sys.exit(f"build_apt_repository: {command[0]} failed: {result.stderr.strip()}")
    return result.stdout


def fingerprint(public_key):
    if not public_key.is_file():
        sys.exit(f"build_apt_repository: {public_key} is missing, see packaging/apt/README.md")
    if "PRIVATE KEY" in public_key.read_text(encoding="ascii"):
        sys.exit(f"build_apt_repository: {public_key} contains a private key")
    lines = run("gpg", "--batch", "--with-colons", "--show-keys", public_key).splitlines()
    if sum(line.startswith("pub:") for line in lines) != 1:
        sys.exit(f"build_apt_repository: {public_key} must contain exactly one key")
    return next(line.split(":")[9] for line in lines if line.startswith("fpr:"))


def describe(package):
    """Returns the architecture and the entry of a package in the index."""
    match = PACKAGE.fullmatch(package.name)
    if not match:
        sys.exit(f"build_apt_repository: unexpected file {package.name}")
    fields = run("dpkg-deb", "--field", package).rstrip("\n")
    for field in ("Package: uniglow", f"Version: {match[1]}", f"Architecture: {match[2]}"):
        if field not in fields.split("\n"):
            sys.exit(f"build_apt_repository: {package.name} does not contain '{field}'")
    content = package.read_bytes()
    return match[2], (f"{fields}\nFilename: {POOL}/{package.name}\nSize: {len(content)}\n"
                      f"SHA256: {hashlib.sha256(content).hexdigest()}\n")


def write_indexes(packages, suite):
    entries = {name: [] for name in ARCHITECTURES}
    for package in packages:
        architecture, entry = describe(package)
        entries[architecture].append(entry)
    for architecture, texts in entries.items():
        directory = suite / f"main/binary-{architecture}"
        directory.mkdir(parents=True)
        content = "\n".join(texts).encode()
        (directory / "Packages").write_bytes(content)
        (directory / "Packages.gz").write_bytes(gzip.compress(content, 9, mtime=0))


def write_release(suite):
    lines = ["Origin: Uniglow", "Label: Uniglow", "Suite: stable", "Codename: stable",
             f"Date: {email.utils.formatdate(usegmt=True)}",
             f"Architectures: {' '.join(ARCHITECTURES)}", "Components: main",
             "Description: Releases of Uniglow", "SHA256:"]
    for file in sorted(suite.rglob("Packages*")):
        content = file.read_bytes()
        lines.append(f" {hashlib.sha256(content).hexdigest()} {len(content)} "
                     f"{file.relative_to(suite).as_posix()}")
    (suite / "Release").write_text("\n".join(lines) + "\n", encoding="utf-8")


def sign(suite, private_key, key_id):
    with tempfile.TemporaryDirectory() as home:
        gpg = ("gpg", "--homedir", home, "--batch", "--yes")
        try:
            run(*gpg, "--import", input=private_key)
            # Fails if the private key does not belong to the public key.
            signer = (*gpg, "--local-user", key_id, "--digest-algo", "SHA512")
            run(*signer, "--clear-sign", "--output", suite / "InRelease", suite / "Release")
            run(*signer, "--armor", "--detach-sign", "--output", suite / "Release.gpg", suite / "Release")
        finally:
            subprocess.run(["gpgconf", "--homedir", home, "--kill", "gpg-agent"], check=False)


def main(arguments):
    if len(arguments) not in (2, 3):
        sys.exit("usage: build_apt_repository.py PACKAGE_DIRECTORY OUTPUT_DIRECTORY [PUBLIC_KEY]")
    source, output = map(pathlib.Path, arguments[:2])
    public_key = pathlib.Path(arguments[2]) if len(arguments) == 3 else PACKAGING / "uniglow.asc"
    private_key = os.environ.get("UNIGLOW_APT_KEY", "")
    if not private_key.strip():
        sys.exit("build_apt_repository: UNIGLOW_APT_KEY is empty, see packaging/apt/README.md")
    key_id = fingerprint(public_key)
    packages = sorted(source.iterdir())
    if not packages:
        sys.exit("build_apt_repository: there are no packages")
    if output.exists():
        sys.exit(f"build_apt_repository: {output} exists already")

    suite = output / "dists/stable"
    write_indexes(packages, suite)
    write_release(suite)
    sign(suite, private_key, key_id)
    (output / POOL).mkdir(parents=True)
    for package in packages:
        shutil.copyfile(package, output / POOL / package.name)
    shutil.copyfile(public_key, output / "uniglow.asc")
    shutil.copyfile(PACKAGING / "uniglow.sources", output / "uniglow.sources")


if __name__ == "__main__":
    main(sys.argv[1:])

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of the APT repository, with the real apt and a key made for the test.

Uses only the Python standard library, dpkg-deb, gpg and apt. Changes nothing on
the computer: apt works in a temporary directory.
"""

import functools
import http.server
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts/build_apt_repository.py"
SOURCES = ROOT / "packaging/apt/uniglow.sources"
URL = "https://tschechniker.github.io/Uniglow/apt"
VERSIONS = ("1.9.0", "1.10.0", "1.2.0")


def run(*command, **options):
    return subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)


def make_key(directory):
    """Returns the private and the public key."""
    with tempfile.TemporaryDirectory() as home:
        gpg = ("gpg", "--homedir", home, "--batch")
        # The same command as in packaging/apt/README.md.
        result = run(*gpg, "--passphrase", "", "--quick-generate-key", "Uniglow APT repository",
                     "ed25519", "sign", "never")
        assert result.returncode == 0, result.stderr
        public = directory / "public.asc"
        public.write_text(run(*gpg, "--armor", "--export").stdout)
        private = run(*gpg, "--armor", "--export-secret-keys").stdout
        run("gpgconf", "--homedir", home, "--kill", "gpg-agent")
    return private, public


def make_package(directory, version, architecture):
    with tempfile.TemporaryDirectory() as name:
        root = pathlib.Path(name) / "package"
        (root / "DEBIAN").mkdir(parents=True)
        root.chmod(0o755)
        (root / "DEBIAN").chmod(0o755)
        (root / "content").write_text(f"{version} {architecture}")
        (root / "DEBIAN/control").write_text(
            f"Package: uniglow\nVersion: {version}\nArchitecture: {architecture}\n"
            "Maintainer: Test <test@example.com>\nDescription: test\n Second line\n")
        directory.mkdir(exist_ok=True)
        package = directory / f"uniglow_{version}_{architecture}.deb"
        result = run("dpkg-deb", "--root-owner-group", "--build", root, package)
        assert result.returncode == 0, result.stderr
    return package


class Quiet(http.server.SimpleHTTPRequestHandler):
    def log_message(self, *_):
        pass


class RepositoryTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.shared = pathlib.Path(directory.name)
        cls.private, cls.public = make_key(cls.shared)
        cls.packages = cls.shared / "packages"
        for version in VERSIONS:
            for architecture in ("amd64", "arm64"):
                make_package(cls.packages, version, architecture)
        result = cls.build(cls.packages, cls.shared / "site")
        assert result.returncode == 0, result.stderr

    @classmethod
    def build(cls, packages, output, private=None, public=None):
        key = cls.private if private is None else private
        return run(sys.executable, SCRIPT, packages, output, public or cls.public,
                   env={**os.environ, "UNIGLOW_APT_KEY": key})

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        self.site = self.root / "site"
        shutil.copytree(self.shared / "site", self.site)
        server = http.server.ThreadingHTTPServer(
            ("127.0.0.1", 0), functools.partial(Quiet, directory=str(self.site)))
        threading.Thread(target=server.serve_forever, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.address = f"http://127.0.0.1:{server.server_port}"

    def apt(self, *arguments, architecture="amd64"):
        """Runs apt like a user who has followed the README, but in a temporary directory."""
        root = self.root / f"apt-{architecture}"
        if not root.exists():
            for name in ("etc/sources.list.d", "etc/preferences.d", "etc/apt.conf.d",
                         "state/lists/partial", "cache/archives/partial", "download"):
                (root / name).mkdir(parents=True)
            (root / "status").touch()
            shutil.copy(self.public, root / "uniglow.asc")
            text = (self.site / "uniglow.sources").read_text()
            text = text.replace(URL, self.address)
            text = text.replace("/etc/apt/keyrings/uniglow.asc", str(root / "uniglow.asc"))
            (root / "etc/sources.list.d/uniglow.sources").write_text(text)
        options = {"Dir::Etc": root / "etc", "Dir::State": root / "state",
                   "Dir::State::status": root / "status", "Dir::Cache": root / "cache",
                   "APT::Architecture": architecture, "APT::Architectures": architecture,
                   "APT::Sandbox::User": "", "Acquire::Languages": "none",
                   "Acquire::http::Proxy": "DIRECT", "APT::Update::Error-Mode": "any"}
        # Read before the configuration of the computer, which is then never used.
        config = root / "apt.conf"
        config.write_text("".join(f'{name} "{value}";\n' for name, value in options.items()))
        return run("apt-get", "--quiet", *arguments, cwd=root / "download",
                   env={**os.environ, "LC_ALL": "C", "APT_CONFIG": str(config)})

    def test_newest_version_for_each_architecture(self):
        for architecture in ("amd64", "arm64"):
            result = self.apt("update", architecture=architecture)
            self.assertEqual(0, result.returncode, result.stderr)
            self.assertNotIn("W:", result.stderr)
            result = self.apt("install", "--simulate", "uniglow", architecture=architecture)
            self.assertRegex(result.stdout, r"Inst uniglow \(1\.10\.0 Uniglow:stable")
            result = self.apt("download", "uniglow", architecture=architecture)
            self.assertEqual(0, result.returncode, result.stderr)
            name = f"uniglow_1.10.0_{architecture}.deb"
            self.assertEqual((self.packages / name).read_bytes(),
                             (self.root / f"apt-{architecture}/download" / name).read_bytes())

    def test_older_versions_are_available(self):
        self.assertEqual(0, self.apt("update").returncode)
        self.assertEqual(0, self.apt("download", "uniglow=1.2.0").returncode)

    def assert_update_fails(self):
        result = self.apt("update")
        self.assertNotEqual(0, result.returncode, result.stdout)

    def test_changed_index_is_rejected(self):
        for file in self.site.rglob("Packages*"):
            file.write_bytes(file.read_bytes() + b"\n")
        self.assert_update_fails()

    def test_changed_release_is_rejected(self):
        suite = self.site / "dists/stable"
        for name in ("InRelease", "Release"):
            text = (suite / name).read_text()
            (suite / name).write_text(text.replace("Label: Uniglow", "Label: Other"))
        self.assert_update_fails()

    def test_missing_signature_is_rejected(self):
        for name in ("InRelease", "Release.gpg"):
            (self.site / "dists/stable" / name).unlink()
        self.assert_update_fails()

    def test_detached_signature_is_valid(self):
        (self.site / "dists/stable/InRelease").unlink()
        self.assertEqual(0, self.apt("update").returncode)

    def test_other_key_is_rejected(self):
        private, public = make_key(self.root)
        shutil.rmtree(self.site)
        self.assertEqual(0, self.build(self.packages, self.site, private, public).returncode)
        self.assert_update_fails()

    def test_changed_package_is_rejected(self):
        self.assertEqual(0, self.apt("update").returncode)
        package = next(self.site.rglob("uniglow_1.10.0_amd64.deb"))
        content = bytearray(package.read_bytes())
        content[-1] ^= 1
        package.write_bytes(content)
        self.assertNotEqual(0, self.apt("download", "uniglow").returncode)

    def test_private_key_is_not_published(self):
        for file in self.site.rglob("*"):
            if file.is_file():
                self.assertNotIn(b"PRIVATE KEY", file.read_bytes(), file)

    def test_mistakes_with_keys(self):
        _, other = make_key(self.root)
        private = self.root / "private.asc"
        private.write_text(self.private)
        for arguments in ({"private": ""}, {"private": "broken"}, {"public": other},
                          {"public": private}, {"public": self.root / "missing.asc"}):
            result = self.build(self.packages, self.root / "new", **arguments)
            self.assertEqual(1, result.returncode, arguments.keys())
            self.assertIn("build_apt_repository:", result.stderr)
            shutil.rmtree(self.root / "new", ignore_errors=True)

    def test_unexpected_packages(self):
        packages = self.root / "packages"
        packages.mkdir()
        self.assertIn("no packages", self.build(packages, self.root / "new").stderr)
        package = make_package(packages, "1.0.0", "amd64")
        for name in ("uniglow_1.0.1_amd64.deb", "uniglow_1.0.0_arm64.deb", "other_1.0.0_amd64.deb"):
            package = package.rename(packages / name)
            result = self.build(packages, self.root / "new")
            self.assertEqual(1, result.returncode, name)
            self.assertIn(name, result.stderr)
            shutil.rmtree(self.root / "new", ignore_errors=True)

    def test_instructions_match_the_files(self):
        key = re.search(r"^Signed-By: (.*)$", SOURCES.read_text(), re.M).group(1)
        for page in ("README.md", "docs/linux.md"):
            text = (ROOT / page).read_text()
            for name in ("uniglow.asc", "uniglow.sources"):
                self.assertIn(f"{URL}/{name}", text)
                self.assertTrue((self.site / name).is_file())
            self.assertIn(key, text)


if __name__ == "__main__":
    unittest.main(verbosity=2)

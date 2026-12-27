#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of scripts/set_version.py and of the version rules in cliff.toml.

Uses only the Python standard library. The version rules need git-cliff. They
are skipped if it is not installed, unless UNIGLOW_REQUIRE_GIT_CLIFF is set.
"""

import json
import os
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "scripts/set_version.py"
CPP = "lib/core/src/version.cpp"
JSON = "lib/core/library.json"


def cpp_version(root):
    return re.search(r'return "([^"]*)"', (root / CPP).read_text()).group(1)


def json_version(root):
    return json.loads((root / JSON).read_text())["version"]


class SetVersionTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        for name in (CPP, JSON):
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copy(ROOT / name, self.root / name)

    def run_script(self, version):
        return subprocess.run([sys.executable, SCRIPT, version, self.root],
                              capture_output=True, text=True)

    def test_repository_is_consistent(self):
        self.assertEqual(cpp_version(ROOT), json_version(ROOT))

    def test_changes_only_the_version(self):
        old = cpp_version(ROOT)
        self.assertEqual(0, self.run_script("12.34.56").returncode)
        for name in (CPP, JSON):
            expected = (ROOT / name).read_text().replace(old, "12.34.56")
            self.assertEqual(expected, (self.root / name).read_text())
        self.assertEqual("12.34.56", json_version(self.root))

    def test_rejects_invalid_versions(self):
        for version in ("", "1", "1.2", "1.2.3.4", "v1.2.3", "01.2.3", "1.2.3-rc1",
                        '1.2.3"', "1.2.3\n"):
            with self.subTest(version=version):
                self.assertEqual(1, self.run_script(version).returncode)
                self.assertEqual(cpp_version(ROOT), cpp_version(self.root))

    def test_changes_nothing_if_a_place_is_missing(self):
        (self.root / JSON).write_text("{}\n")
        result = self.run_script("12.34.56")
        self.assertEqual(1, result.returncode)
        self.assertIn(JSON, result.stderr)
        self.assertEqual(cpp_version(ROOT), cpp_version(self.root))


@unittest.skipUnless(shutil.which("git-cliff") or "UNIGLOW_REQUIRE_GIT_CLIFF" in os.environ,
                     "git-cliff is not installed")
class VersionRulesTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.repository = directory.name
        self.git("init", "--quiet", "--initial-branch=main")

    def git(self, *arguments):
        subprocess.run(["git", "-c", "user.name=Test", "-c", "user.email=test@example.org",
                        "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false",
                        "-c", "core.hooksPath=/dev/null", *arguments],
                       cwd=self.repository, check=True, capture_output=True)

    def commit(self, message):
        self.git("commit", "--quiet", "--allow-empty", "-m", message)

    def cliff(self, *arguments):
        return subprocess.run(["git-cliff", "--config", ROOT / "cliff.toml", *arguments],
                              cwd=self.repository, check=True, capture_output=True,
                              text=True).stdout

    def next_version(self, tag, *messages):
        self.commit("feat: start")
        self.git("tag", tag)
        for message in messages:
            self.commit(message)
        return self.cliff("--bumped-version").strip()

    def test_first_release(self):
        self.commit("feat: start")
        self.assertEqual("v0.1.0", self.cliff("--bumped-version").strip())

    def test_fix(self):
        self.assertEqual("v0.1.1", self.next_version("v0.1.0", "fix(dmx): a", "docs: b"))

    def test_perf(self):
        self.assertEqual("v0.1.1", self.next_version("v0.1.0", "perf: a"))

    def test_feature(self):
        self.assertEqual("v0.2.0", self.next_version("v0.1.3", "feat(web): a", "fix: b"))

    def test_breaking_change_before_1_0(self):
        self.assertEqual("v0.2.0", self.next_version(
            "v0.1.3", "fix!: a\n\nBREAKING CHANGE: b"))

    def test_breaking_change_after_1_0(self):
        self.assertEqual("v2.0.0", self.next_version(
            "v1.2.3", "feat!: a\n\nBREAKING CHANGE: b"))

    def test_nothing_to_release(self):
        self.assertEqual("v0.1.0", self.next_version(
            "v0.1.0", "docs: a", "ci: b", "chore: c", "test: d", "style: e", "build: f",
            "Merge pull request #1 from somewhere"))

    def test_changelog(self):
        self.next_version(
            "v0.1.0", "feat(web): add <b>view</b>", "fix: repair it", "chore: release 0.1.0",
            "Merge pull request #1 from somewhere",
            "feat(dmx)!: move it\n\nBREAKING CHANGE: addresses changed")
        text = self.cliff("--unreleased", "--tag", "v0.2.0")
        for expected in ("### Breaking changes", "addresses changed", "### Features",
                         "**web:**", "### Fixes", "repair it"):
            self.assertIn(expected, text)
        for unexpected in ("release 0.1.0", "Merge pull", "start", "<b>"):
            self.assertNotIn(unexpected, text)


if __name__ == "__main__":
    unittest.main()

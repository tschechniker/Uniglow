#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of scripts/embed_web.py. Uses only the Python standard library."""

import gzip
import json
import os
import pathlib
import re
import subprocess
import sys
import tempfile
import unittest

SCRIPT = pathlib.Path(__file__).resolve().parents[2] / "scripts/embed_web.py"


class EmbedWebTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.web = pathlib.Path(directory.name) / "web"
        self.output = pathlib.Path(directory.name) / "out/embedded.h"
        self.skill = pathlib.Path(directory.name) / "skill"
        self.skill.mkdir()
        (self.skill / "SKILL.md").write_text("---\nname: x\n---\n\n# Set “up”\n\n---\n")
        (self.skill / "example.json").write_text("{}\n")
        self.library = pathlib.Path(directory.name) / "fixtures.json"
        self.library.write_text('[\n["Maker","Spöt"]\n]\n')
        (self.web / "js").mkdir(parents=True)
        (self.web / "index.html").write_text("<!doctype html>")
        (self.web / "js/app.js").write_text("export {};")

    def run_script(self):
        return subprocess.run([sys.executable, SCRIPT, self.web, self.skill, self.library, self.output],
                              capture_output=True, text=True)

    def assert_rejected(self, reason):
        result = self.run_script()
        self.assertEqual(1, result.returncode)
        self.assertIn(reason, result.stderr)
        self.assertFalse(self.output.exists())

    def test_contains_all_files(self):
        self.assertEqual(0, self.run_script().returncode)
        text = self.output.read_text()
        self.assertEqual(["/index.html", "/js/app.js", "/js/ai-setup.js", "/js/lights.js"], re.findall(r'\{"([^"]+)"', text))
        arrays = [bytes(int(number) for number in body.replace("\n", "").split(",") if number.strip())
                  for body in re.findall(r"\[\] = \{\n([\d, \n]+)\}", text)]
        *files, script, lights = [gzip.decompress(content) for content in arrays]
        self.assertEqual([b"<!doctype html>", b"export {};"], files)
        text = re.fullmatch(r"export default (.+);\n", script.decode())[1]
        self.assertEqual("# Set “up”\n\n---\n\n## example.json\n\n```json\n{}\n```\n", json.loads(text))
        self.assertEqual('export default [["Maker","Spöt"]];\n', lights.decode())

    def embedded(self):
        """Returns the texts of the web files by their path."""
        text = self.output.read_text()
        arrays = [bytes(int(number) for number in body.replace("\n", "").split(",") if number.strip())
                  for body in re.findall(r"\[\] = \{\n([\d, \n]+)\}", text)]
        return dict(zip(re.findall(r'\{"([^"]+)"', text), (gzip.decompress(array).decode() for array in arrays)))

    def test_comments(self):
        """Only whole lines of comments are left out, never code."""
        (self.web / "js/app.js").write_text(
            "// license\n// more\nconst a = 'http://x'; // behind\n  // indented\n\nconst b = `/*\n*/`;\n// last")
        (self.web / "app.css").write_text(
            "/* license */\na {}\n/* one\n * two */\n  /* x */ b {}\nc { /* y */ d: e; }\n/* f */\n/* g */\n")
        (self.web / "index.html").write_text("<!doctype html>\n// text\n/* text */\n")
        self.assertEqual(0, self.run_script().returncode)
        files = self.embedded()
        self.assertEqual("// license\nconst a = 'http://x'; // behind\n\nconst b = `/*\n*/`;\n", files["/js/app.js"])
        self.assertEqual("/* license */\na {}\n  /* x */ b {}\nc { /* y */ d: e; }\n", files["/app.css"])
        self.assertEqual("<!doctype html>\n// text\n/* text */\n", files["/index.html"])

    def test_library(self):
        """Has a budget of its own."""
        self.library.write_text(json.dumps([os.urandom(25_000).hex() for _ in range(2)]))
        self.assertEqual(0, self.run_script().returncode)
        self.output.unlink()
        self.library.write_text(json.dumps([os.urandom(35_000).hex() for _ in range(2)]))
        self.assert_rejected("the library has")
        self.library.write_text("[")
        self.assert_rejected("not readable")
        self.library.unlink()
        self.assert_rejected("not readable")

    def test_skill_changes_the_header(self):
        self.run_script()
        before = self.output.read_text()
        (self.skill / "example.json").write_text("[]")
        self.run_script()
        self.assertNotEqual(before, self.output.read_text())

    def test_incomplete_skill(self):
        (self.skill / "SKILL.md").write_text("# No metadata")
        self.assert_rejected("metadata")
        (self.skill / "SKILL.md").write_text("---\nname: x\n---\ntext")
        (self.skill / "example.json").unlink()
        self.assert_rejected("example.json")

    def test_generated_file_in_the_web_directory(self):
        for name in ("ai-setup.js", "lights.js"):
            (self.web / "js" / name).write_text("export {};")
            self.assert_rejected(f"{name} is a generated file")
            (self.web / "js" / name).unlink()

    def test_unchanged_files_keep_the_header(self):
        self.run_script()
        os.utime(self.output, (1, 1))
        os.utime(self.web / "index.html", (5, 5))
        self.run_script()
        self.assertEqual(1, self.output.stat().st_mtime)
        (self.web / "index.html").write_text("<!doctype html><p>")
        self.run_script()
        self.assertNotEqual(1, self.output.stat().st_mtime)

    def test_budget(self):
        # Random data does not compress, gzip adds about 30 bytes to each file.
        (self.web / "js/app.js").write_bytes(os.urandom(100 * 1024 - 400))
        self.assertEqual(0, self.run_script().returncode)
        self.output.unlink()
        (self.web / "js/app.js").write_bytes(os.urandom(100 * 1024))
        self.assert_rejected("allowed are 102400")

    def test_foreign_files(self):
        for name in ("notes.txt", ".hidden.js", "with space.js"):
            file = self.web / name
            file.write_text("x")
            self.assert_rejected(name)
            file.unlink()

    def test_links(self):
        (self.web / "link.js").symlink_to(self.web / "js/app.js")
        self.assert_rejected("link")

    def test_missing_index(self):
        (self.web / "index.html").unlink()
        self.assert_rejected("index.html")


if __name__ == "__main__":
    unittest.main()

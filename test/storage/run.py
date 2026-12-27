#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests all implementations of uniglow::Storage with the same expectations.

Uses only the Python standard library and a C++ compiler.
"""

import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
HERE = ROOT / "test/storage"
CXX = os.environ.get("CXX", "g++")
FLAGS = ["-std=c++17", "-O2", "-Wall", "-Wextra", "-Wshadow", "-Werror", "-pthread"]


class StorageTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.build = pathlib.Path(directory.name)

    def run_checked(self, *command):
        result = subprocess.run([str(part) for part in command], capture_output=True, text=True)
        self.assertEqual(0, result.returncode, result.stdout + result.stderr)
        return result.stdout

    def test_file_storage(self):
        program = self.build / "file_storage"
        self.run_checked(CXX, *FLAGS, f"-I{ROOT}/src", f"-I{ROOT}/lib/core/include",
                         HERE / "file_storage.cpp", ROOT / "src/platform/linux/file_storage.cpp",
                         "-o", program)
        self.run_checked(program, self.build / "data")


if __name__ == "__main__":
    unittest.main()

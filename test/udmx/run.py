#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests the output through a uDMX adapter, with a simulated kernel.

Uses only the Python standard library and a C++ compiler with sanitizers.
"""

import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CXX = os.environ.get("CXX", "g++")
FLAGS = ["-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Wshadow", "-Werror", "-pthread",
         "-fno-sanitize-recover=all"]
SOURCES = [ROOT / "test/udmx/adapter.cpp",
           *(ROOT / f"src/platform/linux/{name}.cpp" for name in ("kernel", "render_thread", "udmx_device",
                                                           "udmx_output")),
           ROOT / "lib/core/src/dmx.cpp"]


class UdmxTest(unittest.TestCase):
    def check(self, sanitizers):
        with tempfile.TemporaryDirectory() as directory:
            program = pathlib.Path(directory) / "adapter"
            for command in ([CXX, *FLAGS, f"-fsanitize={sanitizers}", f"-I{ROOT}/src",
                             f"-I{ROOT}/lib/core/include", *map(str, SOURCES), "-o", str(program)],
                            [str(program)]):
                result = subprocess.run(command, capture_output=True, text=True, timeout=300)
                self.assertEqual(0, result.returncode, result.stdout + result.stderr)

    def test_memory(self):
        self.check("address,undefined")

    def test_threads(self):
        self.check("thread")


if __name__ == "__main__":
    unittest.main()

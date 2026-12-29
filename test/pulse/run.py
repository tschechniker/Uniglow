#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests the protocol of PulseAudio with valid, damaged and truncated messages.

Uses only the Python standard library and a C++ compiler with sanitizers.
"""

import os
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CXX = os.environ.get("CXX", "g++")
FLAGS = ["-std=c++17", "-O1", "-g", "-Wall", "-Wextra", "-Wshadow", "-Werror",
         "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]


class PulseTest(unittest.TestCase):
    def test_protocol(self):
        with tempfile.TemporaryDirectory() as directory:
            program = pathlib.Path(directory) / "protocol"
            sources = [ROOT / "test/pulse/protocol.cpp",
                       ROOT / "src/platform/linux/pulse_protocol.cpp",
                       *(ROOT / f"lib/core/src/{name}.cpp"
                         for name in ("audio", "beat_tracker", "energy", "fft", "name", "sound_profile"))]
            for command in ([CXX, *FLAGS, f"-I{ROOT}/src", f"-I{ROOT}/lib/core/include",
                             *map(str, sources), "-o", str(program)], [str(program)]):
                result = subprocess.run(command, capture_output=True, text=True)
                self.assertEqual(0, result.returncode, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

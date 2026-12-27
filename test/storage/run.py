#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests all implementations of uniglow::Storage with the same expectations.

Uses only the Python standard library and a C++ compiler. NvsStorage runs with
the original NVS code of ESP-IDF, which PlatformIO installs for the firmware.
Without it, that test is skipped, unless UNIGLOW_REQUIRE_IDF is set.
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


PLATFORMIO = pathlib.Path(
    os.environ.get("PLATFORMIO_CORE_DIR", pathlib.Path.home() / ".platformio"))
NVS = PLATFORMIO / "packages/framework-espidf/components/nvs_flash"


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

    @unittest.skipUnless(NVS.is_dir() or os.environ.get("UNIGLOW_REQUIRE_IDF"),
                         "ESP-IDF is not installed")
    def test_nvs_storage(self):
        # The code of ESP-IDF needs C++20 and has warnings.
        sources = [path for path in sorted(NVS.glob("src/*.cpp"))
                   if path.name != "nvs_encrypted_partition.cpp"]
        self.assertTrue(sources, f"no NVS in {NVS}")
        includes = [f"-I{HERE}/idf", *(f"-isystem{NVS / name}" for name in
                                       ("include", "private_include", "src"))]
        makefile = self.makefile(sources, includes)
        self.run_checked("make", "-s", "-j", os.cpu_count() or 1, "-f", makefile)
        print(self.run_checked(self.build / "nvs_storage"))

    def makefile(self, nvs_sources, includes):
        """Compiles in parallel, because NVS consists of many files."""
        own = [HERE / "nvs_storage.cpp", HERE / "simulated_flash.cpp",
               ROOT / "src/platform/esp32/nvs_storage.cpp",
               *sorted((ROOT / "lib/core/src").glob("*.cpp"))]
        base = [f"-I{ROOT}/src", f"-I{ROOT}/lib/core/include", *includes]
        rules = []
        objects = []
        for number, source in enumerate([*nvs_sources, *own]):
            flags = FLAGS if source in own else ["-std=c++20", "-O2", "-w", "-DESP_PLATFORM"]
            target = f"{self.build}/{number}.o"
            objects.append(target)
            rules.append(f"{target}:\n\t{CXX} {' '.join([*flags, *base])} -c {source} -o $@\n")
        # The encryption is missing, because nobody uses it here.
        link = (f"{self.build}/nvs_storage: {' '.join(objects)}\n"
                f"\t{CXX} -no-pie -Wl,--unresolved-symbols=ignore-all $^ -o $@\n")
        path = self.build / "Makefile"
        path.write_text(link + "".join(rules))
        return path


if __name__ == "__main__":
    unittest.main()

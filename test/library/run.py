#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of scripts/import_fixtures.py, and of the library that it created.

Sends every mode of the library to the real program, which checks it like a
fixture from the interface. Uses only the Python standard library.

Usage: pio run -e native && test/library/run.py [unittest options]
The environment variable UNIGLOW_BINARY selects another program.
"""

import gzip
import http.client
import json
import pathlib
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import import_fixtures  # noqa: E402
from screenshots import TIMEOUT, uniglow  # noqa: E402

LIBRARY = ROOT / "library"
BUDGET_BYTES = 60 * 1024  # compressed
UNIVERSE = 512


def to_fixture(tokens, extras):
    """What the interface sends for a mode of the library, see library/README.md."""
    tokens = tokens.split(" ")
    extras = dict(extras)
    channels = []
    for number, token in enumerate(tokens, 1):
        function, _, section = token.partition("@")
        if token == "-" or function.endswith(".fine"):
            continue
        if token.startswith("="):
            channels.append({"type": "fixed", "channel": number, "value": int(token[1:])})
            continue
        fine = f"{function}.fine" + (f"@{section}" if section else "")
        channels.append({"type": function, "channel": number,
                         **({"fine": tokens.index(fine) + 1} if fine in tokens else {}),
                         **({"section": int(section)} if section else {})})
    if "gobos" in extras:
        extras["gobos"] = [{"name": name, "value": value} for name, value in extras["gobos"]]
    if "sections" in extras:
        extras["sections"] = [{"name": ""}] * extras["sections"]
    return {"name": "x", "address": 1, "footprint": len(tokens), "shutterOpen": 255, "shutterClosed": 0, **extras,
            "channels": channels}


class ImportTest(unittest.TestCase):
    def convert(self, channels, modes=None, kind="Moving Head", physical=""):
        """Converts a definition. Each channel is a preset or a tuple of group, color and ranges."""
        text = ""
        for name, channel in channels.items():
            if isinstance(channel, str):
                text += f'<Channel Name="{name}" Preset="{channel}"/>'
                continue
            group, color, *ranges = channel
            text += f'<Channel Name="{name}"><Group Byte="0">{group}</Group><Colour>{color}</Colour>'
            for low, high, label, *preset in ranges:
                attribute = f' Preset="{preset[0]}"' if preset else ""
                text += f'<Capability Min="{low}" Max="{high}"{attribute}>{label}</Capability>'
            text += "</Channel>"
        for mode, (names, heads) in (modes or {"Mode": (list(channels), [])}).items():
            text += f'<Mode Name="{mode}">'
            text += "".join(f'<Channel Number="{i}">{name}</Channel>' for i, name in enumerate(names))
            text += "".join(f"<Head>{''.join(f'<Channel>{i}</Channel>' for i in head)}</Head>" for head in heads) + "</Mode>"
        with tempfile.TemporaryDirectory() as directory:
            path = pathlib.Path(directory) / "light.qxf"
            path.write_text('<FixtureDefinition xmlns="http://www.qlcplus.org/FixtureDefinition">'
                            '<Creator><Author>A</Author></Creator>'
                            f"<Manufacturer>Maker</Manufacturer><Model>Light</Model><Type>{kind}</Type>{text}{physical}"
                            "</FixtureDefinition>", encoding="utf-8")
            fixture, _, problems = import_fixtures.convert_file(path)
        return fixture[3], [problem for _, problem in problems]

    def assert_mode(self, tokens, extras, *arguments, **options):
        modes, problems = self.convert(*arguments, **options)
        self.assertEqual([], problems)
        self.assertEqual(["Mode", tokens, *([extras] if extras else [])], modes[0])

    def assert_left_out(self, reason, *arguments, **options):
        modes, problems = self.convert(*arguments, **options)
        self.assertEqual(([], [reason]), (modes, problems))

    def test_presets(self):
        self.assert_mode(
            "pan pan.fine tilt dimmer zoom =255 - red",
            {"panRange": 540, "tiltRange": 270, "beam": {"zoom": {"low": 255, "high": 0, "rest": 0.5}}},
            {"Pan": "PositionPan", "Pan fine": "PositionPanFine", "Tilt": "PositionTilt", "Dimmer": "IntensityMasterDimmer",
             "Zoom": "BeamZoomBigSmall", "Speed": "SpeedPanTiltSlowFast", "Empty": "NoFunction", "Red": "IntensityRed"},
            physical='<Physical><Focus PanMax="540" TiltMax="270"/></Physical>')

    def test_unknown_lights(self):
        for name in ("IntensityLime", "IntensityHue", "ColorCTBMixer"):
            self.assert_left_out(f"preset {name}", {"Red": "IntensityRed", "Other": name})
        for kind in ("Laser", "Smoke", "Hazer", "Fan"):
            self.assert_left_out(f"type {kind}", {"Dimmer": "IntensityDimmer"}, kind=kind)
        self.assert_left_out("no light", {"Pan": "PositionPan"})

    def test_yellow_is_only_a_filter_with_cyan_and_magenta(self):
        cmy = {"Cyan": "IntensityCyan", "Magenta": "IntensityMagenta", "Yellow": "IntensityYellow"}
        rgb = {"Red": "IntensityRed", "Green": "IntensityGreen", "Blue": "IntensityBlue"}
        self.assert_mode("cyan magenta yellow", {}, cmy)
        reason = "colors that are neither RGB nor CMY"
        self.assert_left_out(reason, {**rgb, "Yellow": "IntensityYellow"})
        self.assert_left_out(reason, {**rgb, **cmy})

    def test_dimmer_that_can_strobe(self):
        ranges = [(0, 7, "Closed"), (8, 134, "Dimmer 0-100%"), (135, 239, "Strobe slow to fast"), (240, 255, "Open")]
        extras = {"dimmerOff": 0, "dimmerLow": 8, "dimmerHigh": 134}
        self.assert_mode("dimmer", extras, {"Dimmer": ("Intensity", "", *ranges)})
        # A shutter that can also dim is the dimmer if there is no other one.
        shutter = ("Shutter", "", *ranges)
        self.assert_mode("dimmer red", extras, {"Shutter": shutter, "Red": "IntensityRed"})
        self.assert_mode("shutter dimmer", {"shutterOpen": 255, "shutterClosed": 0}, {"Shutter": shutter, "Dimmer": "IntensityDimmer"})

    def test_reversed_dimmer(self):
        self.assert_mode("dimmer", {"dimmerOff": 255, "dimmerLow": 189, "dimmerHigh": 0}, {"Dimmer": (
            "Intensity", "", (0, 189, "Intensity 100% to 0%"), (190, 250, "Strobe"), (251, 255, "Blackout"))})

    def test_dimmer_without_a_clear_range(self):
        self.assert_left_out("dimmer with other functions", {"Dimmer": ("Intensity", "", (0, 127, "Program"), (128, 255, "Sound"))})

    def test_shutter(self):
        dimmer = {"Dimmer": "IntensityDimmer"}
        self.assert_mode("dimmer shutter", {"shutterOpen": 50, "shutterClosed": 0}, {**dimmer, "Shutter": (
            "Shutter", "", (0, 31, "Shut", "ShutterClose"), (32, 69, "Free", "ShutterOpen"), (70, 255, "Strobe", "StrobeSlowToFast"))})
        # Without a closed position, the channel only has to stay open.
        self.assert_mode("dimmer -", {}, {**dimmer, "Strobe": ("Shutter", "", (0, 9, "No function"), (10, 255, "Strobe slow to fast"))})
        self.assert_mode("dimmer =255", {}, {**dimmer, "Strobe": ("Shutter", "", (0, 249, "Strobe fast to slow"), (250, 255, "Open"))})
        self.assert_left_out("shutter without a clear open value", {**dimmer, "Strobe": (
            "Shutter", "", (0, 9, "Closed"), (10, 255, "Strobe slow to fast"))})

    def test_idle_values(self):
        red = {"Red": "IntensityRed"}
        self.assert_mode("red -", {}, {**red, "Mode": ("Effect", "", (0, 9, "No function"), (10, 255, "Program 1"))})
        self.assert_mode("red =225", {}, {**red, "Mode": (
            "Effect", "", (0, 199, "Auto program"), (200, 250, "RGB mode"), (251, 255, "Sound"))})
        for text in ("Reset", "Program 1", "Blackout", "Lamp off", "Strobe"):
            with self.subTest(text):
                self.assert_left_out("unclear idle value", {**red, "Mode": ("Effect", "", (0, 99, text), (100, 255, "Other"))})

    def test_speeds(self):
        red = {"Red": "IntensityRed"}
        self.assert_mode("red =255", {}, {**red, "Pan/Tilt speed": ("Speed", "", (0, 255, "Slow to fast"))})
        self.assert_mode("red -", {}, {**red, "Pan/Tilt speed": ("Speed", "", (0, 255, "Fast to slow"))})
        self.assert_mode("red -", {}, {**red, "Program speed": ("Speed", "", (0, 255, "Slow to fast"))})

    def test_gobos(self):
        ranges = [(0, 9, "Open", "GoboMacro"), (10, 19, "Dots", "GoboMacro"), (20, 29, "Dots", "GoboMacro"),
                  (30, 39, "Dots shake", "GoboShakeMacro"), (40, 49, "Open", "GoboMacro"),
                  (50, 59, "A name that is far too long for it", "GoboMacro"), (60, 255, "Rainbow", "RotationClockwise")]
        gobos = [["Open", 0], ["Dots", 14], ["Dots 2", 24], ["A name that is far too l", 54]]
        self.assert_mode("dimmer gobo", {"gobos": gobos}, {"Dimmer": "IntensityDimmer", "Gobo": ("Gobo", "", *ranges)})
        many = [(i * 10, i * 10 + 9, f"Gobo {i}", "GoboMacro") for i in range(17)]
        self.assert_left_out("more than 16 gobos", {"Dimmer": "IntensityDimmer", "Gobo": ("Gobo", "", *many)})

        self.assert_left_out("gobo channel without a clear list", {"Dimmer": "IntensityDimmer", "Gobo": (
            "Gobo", "", (0, 127, "Gobo selection"), (128, 255, "Gobo rotation"))})

    def test_fine_channel_that_does_something_else(self):
        self.assert_left_out("unknown fine channel", {"Dimmer": "IntensityDimmer", "Zoom fine": (
            "Beam", "", (0, 99, "Not used"), (100, 255, "Reset zoom"))})

    def test_dimmer_among_other_functions(self):
        for name, ranges in (("Dimmer/Strobe", [(0, 189, "Dimmer"), (190, 255, "No function")]),
                             ("Control", [(0, 189, "Dimmer 0-100%"), (190, 255, "No function")])):
            self.assert_left_out("light among other functions", {"Red": "IntensityRed", name: ("Effect", "", *ranges)})

    def test_contradictory_shutter(self):
        self.assert_left_out("shutter with contradictory values", {"Dimmer": "IntensityDimmer", "Shutter": (
            "Shutter", "", (0, 9, "Closed", "ShutterOpen"), (10, 255, "Strobe", "StrobeSlowToFast"))})

    def test_channels_that_change_their_meaning(self):
        text = 'No function<Alias Mode="Mode" Channel="Red" With="Blue"/>'
        self.assert_left_out("channels that change their meaning", {"Red": "IntensityRed", "Blue": "IntensityBlue", "Mode": (
            "Effect", "", (0, 99, text))})

    def test_beam(self):
        self.assert_mode("dimmer goboRotation prism iris", {"beam": {
            "goboRotation": {"stop": 0, "low": 64, "high": 147}, "prism": {"low": 0, "high": 130}, "iris": {"low": 191, "high": 0}}}, {
                "Dimmer": "IntensityDimmer",
                "Gobo rotation": ("Gobo", "", (0, 63, "Index", "RotationIndexed"), (64, 147, "x", "RotationClockwiseSlowToFast"),
                                  (148, 255, "y", "RotationCounterClockwiseSlowToFast")),
                "Prism": ("Prism", "", (0, 7, "Off", "PrismEffectOff"), (8, 252, "On", "PrismEffectOn"), (253, 255, "Macro")),
                "Iris": ("Beam", "", (0, 191, "Max to min"), (192, 255, "Pulse"))})
        self.assert_left_out("iris without a clear direction", {"Dimmer": "IntensityDimmer", "Iris": ("Beam", "", (0, 255, "Iris"))})

    def test_color_programs(self):
        macros = ("Colour", "", (0, 9, "Off"), *((10 * i, 10 * i + 9, f"Color {i}", "ColorMacro") for i in range(1, 5)))
        self.assert_mode("dimmer colorWheel", {}, {"Dimmer": "IntensityDimmer", "Colors": macros})
        rgb = {"Red": "IntensityRed", "Green": "IntensityGreen", "Blue": "IntensityBlue"}
        self.assert_mode("red green blue -", {}, {**rgb, "Colors": macros})
        self.assert_left_out("color programs without a clear idle value", {**rgb, "Colors": (
            "Colour", "", (0, 19, "Red", "ColorMacro"), *macros[4:])})

    def test_sections(self):
        channels = {"Dimmer": "IntensityMasterDimmer", "Red 1": "IntensityRed", "Blue 1": "IntensityBlue",
                    "Red 2": "IntensityRed", "Blue 2": "IntensityBlue", "White": "IntensityWhite"}
        names = list(channels)[:5]
        tokens, extras = "dimmer red@1 blue@1 red@2 blue@2", {"sections": 2}
        for heads in ([], [[1, 2], [3, 4]], [[0, 1, 2], [0, 3, 4]]):
            with self.subTest(heads):
                self.assert_mode(tokens, extras, channels, {"Mode": (names, heads)})
        self.assert_mode("red@1 red@2 blue@1 blue@2", extras, channels, {"Mode": (["Red 1", "Red 2", "Blue 1", "Blue 2"], [])})
        self.assert_left_out("uneven sections", channels)
        self.assert_left_out("second red", channels, {"Mode": (names, [[1, 2, 3], [4]])})

    def test_limits(self):
        channels = {f"Red {i}": "IntensityRed" for i in range(17)}
        self.assert_left_out("more than 16 sections", channels)
        channels = {"Red": "IntensityRed", "Empty": "NoFunction"}
        self.assertEqual([["Mode", "red" + " -" * 511]], self.convert(channels, {"Mode": (["Red"] + ["Empty"] * 511, [])})[0])
        self.assert_left_out("more than 512 channels", channels, {"Mode": (["Red"] + ["Empty"] * 512, [])})

    def test_long_texts_take_no_time(self):
        """Regular expressions must not try all combinations of repeated separators."""
        code = ("import sys; sys.path.insert(0, sys.argv[1]); import import_fixtures as i\n"
                "part = i.Range(0, 255, '', sys.argv[2], ()); i.falls(part); i.dimmer_range([part])")
        for text in ("0" + "->" * 500, "0." + ".." * 500, "100" + "->" * 500, "100." + ".." * 500, "0" + "=>" * 500):
            with self.subTest(text[:6]):
                subprocess.run([sys.executable, "-B", "-c", code, ROOT / "scripts", text], check=True, timeout=10)

    def test_only_reads_the_known_version(self):
        with tempfile.TemporaryDirectory() as directory:
            self.assertEqual(1, import_fixtures.main([directory]))


class LibraryTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.text = (LIBRARY / "fixtures.json").read_text(encoding="utf-8")
        cls.fixtures = json.loads(cls.text)

    def modes(self):
        for maker, model, _, modes in self.fixtures:
            for name, tokens, *extras in modes:
                yield f"{maker} {model}, {name}", tokens, extras[0] if extras else {}

    def find(self, maker, model, channels):
        modes = next(fixture[3] for fixture in self.fixtures if fixture[:2] == [maker, model])
        return next(mode for mode in modes if mode[1].count(" ") + 1 == channels)

    def test_size(self):
        size = len(gzip.compress(self.text.encode(), 9, mtime=0))
        self.assertLessEqual(size, BUDGET_BYTES)
        self.assertGreater(len(self.fixtures), 1000)

    def test_form(self):
        self.assertEqual(self.text, import_fixtures.write_library(self.fixtures))
        names = [(maker, model) for maker, model, _, _ in self.fixtures]
        self.assertEqual(len(names), len(set(names)))
        for maker, model, kind, modes in self.fixtures:
            self.assertTrue(maker and model and kind and modes)
            self.assertEqual(len(modes), len({mode[0] for mode in modes}), f"{maker} {model}")

    def test_notices(self):
        self.assertIn("Apache License", (LIBRARY / "LICENSE").read_text())
        self.assertNotIn("@", (LIBRARY / "AUTHORS").read_text())
        for path in (LIBRARY / "README.md", ROOT / "DEPENDENCIES.md"):
            self.assertIn(import_fixtures.COMMIT[:7], path.read_text(encoding="utf-8"), path)

    def test_uniglow_accepts_every_mode(self):
        with tempfile.TemporaryDirectory() as data, uniglow(data) as port:
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=TIMEOUT)
            for name, tokens, extras in self.modes():
                fixture = to_fixture(tokens, extras)
                connection.request("POST", "/api/check/fixtures", json.dumps(fixture), {"Content-Type": "application/json"})
                response = connection.getresponse()
                content = response.read()
                with self.subTest(name):
                    self.assertEqual(200, response.status, content)
            connection.close()


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compares the skill for AI apps with what Uniglow really accepts.

test/web/run.py imports its example. Uses only the Python standard library.

Usage: pio run -e native && test/skill/run.py [unittest options]
The environment variable UNIGLOW_BINARY selects another program.
"""

import http.client
import json
import pathlib
import re
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from screenshots import TIMEOUT, uniglow  # noqa: E402

SKILL = ROOT / "skills/uniglow-setup"
TEXT = (SKILL / "SKILL.md").read_text(encoding="utf-8")
EFFECT = {"cyclesPerSecond": 0.1, "followsTempo": True, "spread": "same"}


def section(title):
    """The text below a heading, up to the next one."""
    return re.search(rf"^#+ {re.escape(title)}\n(.*?)(?=^#|\Z)", TEXT, re.S | re.M)[1]


def names(text):
    return re.findall(r"`(\w+)`", text)


class SkillTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        data = tempfile.TemporaryDirectory()
        cls.addClassCleanup(data.cleanup)
        program = uniglow(data.name)
        cls.port = program.__enter__()
        cls.addClassCleanup(program.__exit__, None, None, None)

    def request(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=TIMEOUT)
        try:
            connection.request(method, path, None if body is None else json.dumps(body),
                               {"Content-Type": "application/json"})
            response = connection.getresponse()
            return response.status, json.loads(response.read())
        finally:
            connection.close()

    def accepts(self, kind, entry):
        status, content = self.request("POST", f"/api/check/{kind}", entry)
        self.assertIn(status, (200, 400, 422), content)
        return status == 200

    def accepts_fixture(self, channel, **values):
        return self.accepts("fixtures", {"name": "x", "address": 1, "footprint": 9, "shutterOpen": 255,
                                         "shutterClosed": 0, "channels": [channel], **values})

    def accepts_effect(self, kind, **values):
        usual = {
            "dimmers": {"shape": "sine", "low": 0, "high": 1, "hold": 0.5, "fade": 0.2, "pattern": "forward",
                        "width": 1, "beatsPerCycle": 4},
            "movements": {"shape": "circle", "center": [0, 0], "size": [15, 15], "rotation": 0, "seed": 1, "hold": 0,
                          "points": [], "beatsPerCycle": 16},
            "beams": {"function": "focus", "shape": "sine", "low": 0, "high": 1, "beatsPerCycle": 8},
        }[kind]
        scene = {"name": "x", "parts": ["color"], "fadeMs": 0, "fadeBeats": 0, "gradients": [], "dimmers": [],
                 "movements": [], "targets": [], "automation": {"enabled": False, "energy": ["calm"]}}
        return self.accepts("scenes", {**scene, kind: [{**EFFECT, **usual, **values}]})

    def accepts_gobos(self, gobos, order="forward"):
        scene = {"name": "x", "parts": ["beam"], "fadeMs": 0, "fadeBeats": 0, "gradients": [], "dimmers": [],
                 "movements": [], "targets": [], "automation": {"enabled": False, "energy": ["calm"]},
                 "beams": [{**EFFECT, "function": "gobo", "gobos": gobos, "order": order, "seed": 1,
                            "beatsPerCycle": 4}]}
        return self.accepts("scenes", scene)

    def test_metadata(self):
        """The limits of the apps that install skills."""
        metadata = dict(line.split(": ", 1) for line in TEXT.split("---\n")[1].splitlines())
        self.assertEqual(SKILL.name, metadata["name"])
        self.assertRegex(metadata["name"], r"^[a-z0-9-]{1,64}$")
        self.assertLessEqual(len(metadata["description"]), 1024)
        self.assertNotRegex(metadata["description"], r"[<>]|: ")

    def test_format(self):
        number = self.request("GET", "/api/state")[1]["format"]
        found = re.findall(r'"uniglow": (\d+)|`uniglow` is(?: always)? (\d+)', TEXT)
        self.assertEqual({str(number)}, {a or b for a, b in found})
        self.assertEqual(3, len(found))
        self.assertEqual(number, json.loads((SKILL / "example.json").read_text())["uniglow"])

    def test_has_every_channel_type(self):
        table = section("Fixtures").split("| Type | Use |")[1].split("\n\n")[0]
        listed = [name for row in table.splitlines()[2:] for name in names(row.split("|")[1])]
        source = (ROOT / "lib/core/src/show_json.cpp").read_text()
        known = [name for array in ("kNames = {", "kFilterNames")
                 for name in re.findall(r'"(\w+)"', source.split(array)[1].split("};")[0])]
        self.assertEqual(sorted([*known, "fixed"]), sorted(listed))
        for name in listed:
            with self.subTest(name):
                value = {"value": 1} if name == "fixed" else {}
                self.assertTrue(self.accepts_fixture({"type": name, "channel": 1, **value}))
                fine = re.fullmatch("dimmer|red|green|blue|white|amber|uv|cyan|magenta|yellow|pan|tilt|zoom|focus", name)
                self.assertEqual(bool(fine), self.accepts_fixture({"type": name, "channel": 1, "fine": 2, **value}))

    def test_shapes_and_other_names(self):
        effects = section("Effects")
        lines = {name: next(line for line in effects.splitlines() if line.startswith(f"- **{name}:**"))
                 for name in ("Dimmer", "Movement", "Beam")}
        cases = [("dimmers", "shape", lines["Dimmer"].split("`shape`: ")[1].split(".")[0], 6),
                 ("dimmers", "pattern", lines["Dimmer"].split("`pattern` (")[1].split(")")[0], 5),
                 ("movements", "shape", lines["Movement"].split("`shape`: ")[1].split(".")[0], 6),
                 ("beams", "function", lines["Beam"].split("`function`. ")[1].split(" move")[0], 6),
                 ("beams", "shape", lines["Beam"].split("`shape` is ")[1].split(".")[0], 4),
                 ("dimmers", "spread", effects.split("`spread` (")[1].split(")")[0], 5)]
        for kind, member, text, count in cases:
            self.assertEqual(count, len(names(text)))
            for name in names(text):
                with self.subTest(f"{member} {name}"):
                    self.assertTrue(self.accepts_effect(kind, **{member: name}))
        self.assertFalse(self.accepts_effect("dimmers", shape="strobe"))
        for order in names(lines["Beam"].split("the `order` ")[1].split(".")[0]):
            self.assertTrue(self.accepts_gobos(["Stars", 7], order=order), order)
        self.assertFalse(self.accepts_gobos(["Stars", 7], order="center"))

    def test_limits(self):
        for kind, good, bad in (
                ("movements", {"center": [180, 135], "size": [60, 60]}, {"center": [0, 136]}),
                ("movements", {"beatsPerCycle": 256, "cyclesPerSecond": -5}, {"size": [61, 0]}),
                ("dimmers", {"hold": 0.9}, {"hold": 0.91}),
                ("beams", {"low": 1, "high": 0}, {"shape": "pulse"})):
            self.assertTrue(self.accepts_effect(kind, **good), good)
            self.assertFalse(self.accepts_effect(kind, **bad), bad)
        for count in range(11):
            self.assertEqual(2 <= count <= 8, self.accepts_gobos([1] * count), count)

    def test_examples_in_the_text(self):
        """Each piece of JSON in the text is valid."""
        found = [json.loads(text) for text in re.findall(r"`([{\[].*?[}\]])`", TEXT)]
        self.assertGreater(len(found), 5)
        self.assertTrue(self.accepts_fixture({"type": "zoom", "channel": 1},
                                             beam=next(value["beam"] if "beam" in value else value
                                                       for value in found if "zoom" in value)))


if __name__ == "__main__":
    unittest.main()

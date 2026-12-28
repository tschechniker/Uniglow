#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compares docs/hardware with board_pins.h and checks the drawn lines.

Reads the committed files and not the data of the generator, so that mistakes in
the generator are found as well. Uses only the Python standard library.
"""

import pathlib
import re
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ElementTree

ROOT = pathlib.Path(__file__).resolve().parents[2]
DOCS = ROOT / "docs/hardware"
SVG = "{http://www.w3.org/2000/svg}"
BOARDS = {"esp32s3_n16r8": "ESP32S3_N16R8", "lolin_s3": "LOLIN_S3",
          "arduino_nano_esp32": "ARDUINO_NANO_ESP32"}
# The column of each board in the table of the README
README_COLUMNS = {"esp32s3_n16r8": 1, "arduino_nano_esp32": 2, "lolin_s3": 3}
AUDIO = {"A4": 4, "A5": 5, "A6": 6, "A7": 7}
COMPONENTS = {"inlet": "5 V inlet", "fuse": "F1", "bus": "distributor", "max485": "MAX485", "cap": "C1",
              "r1": "R1", "r2": "R2", "di": "R1", "xlr": "XLR", "pcm1808": "PCM1808",
              "jack": "Line input", "plug": "Internal USB-C plug", "board": "Board"}


def dmx_pins():
    text = (ROOT / "src/platform/esp32/board_pins.h").read_text(encoding="utf-8")
    pins = {}
    for macro, body in re.findall(r"defined\(UNIGLOW_BOARD_(\w+)\)(.*?)(?=#el|#endif)", text, re.S):
        pins[macro] = int(re.search(r"kDmxTx = GPIO_NUM_(\d+)", body).group(1))
    return pins


def table(board):
    """The wires in the tables: number -> cells"""
    rows = {}
    for line in (DOCS / f"wiring-{board}.md").read_text(encoding="utf-8").splitlines():
        cells = [cell.strip() for cell in line.strip("|").split("|")]
        if re.fullmatch(r"[PDA]\d+", cells[0]):
            assert cells[0] not in rows, f"{cells[0]} appears twice"
            rows[cells[0]] = cells
    return rows


class Diagram:
    def __init__(self, board):
        self.root = ElementTree.parse(DOCS / f"wiring-{board}.svg").getroot()
        self.wires = {}
        for line in self.root.iter(f"{SVG}polyline"):
            if line.get("id"):
                points = [tuple(float(n) for n in point.split(",")) for point in line.get("points").split()]
                self.wires[line.get("id")] = (line, points)
        self.texts = [(float(t.get("x")), float(t.get("y")), t.text) for t in self.root.iter(f"{SVG}text")]
        self.dots = {(float(c.get("cx")), float(c.get("cy"))) for c in self.root.iter(f"{SVG}circle")}

    def label_of(self, point):
        """The pin label that is drawn next to a point inside the component."""
        x, y = point
        near = [(abs(tx - x), text) for tx, ty, text in self.texts if abs(tx - x) <= 13 and abs(ty - 6 - y) <= 1]
        return min(near)[1] if near else None


class HardwareTest(unittest.TestCase):
    def test_all_boards_are_covered(self):
        self.assertEqual(set(BOARDS.values()), set(dmx_pins()))
        self.assertEqual(set(BOARDS), {path.stem[len("wiring-"):] for path in DOCS.glob("wiring-*.svg")})

    def test_files_are_up_to_date(self):
        with tempfile.TemporaryDirectory() as directory:
            subprocess.run([sys.executable, ROOT / "scripts/wiring_diagrams.py", directory], check=True)
            created = sorted(pathlib.Path(directory).iterdir())
            self.assertEqual(2 * len(BOARDS), len(created))
            for path in created:
                self.assertEqual(path.read_bytes(), (DOCS / path.name).read_bytes(),
                                 f"{path.name} is outdated, run scripts/wiring_diagrams.py")

    def test_dmx_pin(self):
        for board, macro in BOARDS.items():
            with self.subTest(board):
                gpio = dmx_pins()[macro]
                source = table(board)["D1"][1]
                self.assertRegex(source, rf"^Board .*\(GPIO{gpio}\)")
                diagram = Diagram(board)
                _, points = diagram.wires["D1"]
                label = re.search(r"`(.+?)`", source).group(1)
                self.assertEqual(f"{label} · GPIO{gpio}", diagram.label_of(points[0]))

    def test_dmx_pin_in_the_readme(self):
        text = (ROOT / "README.md").read_text(encoding="utf-8")
        cells = re.search(r"^\| DI\b.*$", text, re.M).group(0).strip("|").split("|")
        for board, column in README_COLUMNS.items():
            with self.subTest(board):
                self.assertRegex(cells[column], rf"GPIO{dmx_pins()[BOARDS[board]]}\b")

    def test_audio_pins(self):
        for board in BOARDS:
            for wire, gpio in AUDIO.items():
                with self.subTest(board=board, wire=wire):
                    self.assertIn(f"(GPIO{gpio})", table(board)[wire][1])
                    diagram = Diagram(board)
                    self.assertTrue(diagram.label_of(diagram.wires[wire][1][0]).endswith(f"· GPIO{gpio}")
                                    or diagram.label_of(diagram.wires[wire][1][-1]).endswith(f"· GPIO{gpio}"))

    def test_diagram_matches_the_table(self):
        for board in BOARDS:
            rows, diagram = table(board), Diagram(board)
            self.assertEqual(set(rows), set(diagram.wires))
            labels = {text for _, _, text in diagram.texts}
            for name, cells in rows.items():
                with self.subTest(board=board, wire=name):
                    line, points = diagram.wires[name]
                    self.assertIn(f"{name} {cells[3]}", labels)
                    for cell, end in ((cells[1], line.get("data-from")), (cells[2], line.get("data-to"))):
                        component, key = end.split(".", 1)
                        self.assertIn(COMPONENTS[component], cell)
                        if component == "bus":
                            self.assertTrue(cell.startswith(key))
                        # The label that is drawn at one end of the line is the one in the table.
                        if component in ("board", "max485", "pcm1808", "xlr") and key not in ("LIN", "RIN", "AGND"):
                            label = re.search(r"`(.+?)`", cell).group(1)
                            drawn = [diagram.label_of(points[0]), diagram.label_of(points[-1])]
                            self.assertTrue(any(text and text.split(" ")[0] == label for text in drawn),
                                            f"{label} not in {drawn}")

    def test_lines(self):
        """Lines end at a dot and never run on top of each other."""
        for board in BOARDS:
            diagram = Diagram(board)
            used = {}
            for name, (_, points) in diagram.wires.items():
                with self.subTest(board=board, wire=name):
                    self.assertIn(points[0], diagram.dots)
                    self.assertIn(points[-1], diagram.dots)
                    for (x1, y1), (x2, y2) in zip(points, points[1:]):
                        self.assertTrue(x1 == x2 or y1 == y2)
                        axis, position = ("x", x1) if x1 == x2 else ("y", y1)
                        low, high = sorted((y1, y2) if x1 == x2 else (x1, x2))
                        for other, start, end in used.get((axis, position), []):
                            # Both start at the GND pin of the MAX485.
                            if {name, other} != {"P7", "D7"}:
                                self.assertFalse(low < end and start < high, f"{name} runs on top of {other}")
                        used.setdefault((axis, position), []).append((name, low, high))

    def test_safety_rules(self):
        for board in BOARDS:
            with self.subTest(board):
                rows = table(board)
                ends = " ".join(cell for cells in rows.values() for cell in cells[1:3])
                self.assertNotIn("MAX485 `RO`", ends)
                self.assertNotIn("Board `VBUS`", ends)
                self.assertNotIn("Board `VIN`", ends)
                self.assertEqual("R1", rows["D1"][2])
                self.assertIn("3.3V", rows["A2"][2])
                xlr = {re.search(r"XLR `(\d)`", cells[2]).group(1): cells[1]
                       for cells in rows.values() if "XLR" in cells[2]}
                self.assertEqual({"1": "MAX485 `GND`", "2": "MAX485 `B`", "3": "MAX485 `A`"}, xlr)

    def test_links(self):
        for path in [ROOT / "README.md", *DOCS.glob("*.md")]:
            for target in re.findall(r"\]\(([^)#:]+)(?:#[^)]*)?\)", path.read_text(encoding="utf-8")):
                with self.subTest(file=path.name, link=target):
                    self.assertTrue((path.parent / target).exists())


if __name__ == "__main__":
    unittest.main()

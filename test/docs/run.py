#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests the links and pictures of the documentation, and the script that creates the pictures.

Uses only the Python standard library. Does not need Firefox.

Usage: test/docs/run.py [unittest options]
"""

import pathlib
import re
import struct
import sys
import unittest
import zlib

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
import screenshots  # noqa: E402

IMAGES = ROOT / "docs/images"
PAGES = [ROOT / "README.md", ROOT / "library/README.md", *sorted((ROOT / "docs").rglob("*.md")),
         *sorted((ROOT / "skills").rglob("*.md"))]
REPOSITORY = "https://github.com/tschechniker/Uniglow/blob/v@VERSION@/"
MAX_IMAGES_BYTES = 5 * 1024 * 1024


def without_code(text):
    return re.sub(r"^```.*?^```", "", text, flags=re.S | re.M)


def anchors(path):
    """The anchors that GitHub creates for the headings of a page."""
    titles = re.findall(r"^#{1,6} (.+)$", without_code(path.read_text(encoding="utf-8")), re.M)
    return {re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-") for title in titles}


def links(text):
    text = without_code(text)
    return re.findall(r"\]\(([^)\s]+)\)", text) + re.findall(r'(?:href|src|srcset)="([^"]+)"', text)


def chunks(data):
    position = 8
    while position < len(data):
        length, kind = struct.unpack(">I4s", data[position:position + 8])
        content = data[position + 8:position + 8 + length]
        checksum, = struct.unpack(">I", data[position + 8 + length:position + 12 + length])
        assert checksum == zlib.crc32(kind + content), kind
        yield kind, content
        position += length + 12


def draw(data):
    """Draws an animation like a browser and returns the pixels of each frame."""
    canvas, frames, area = {}, [], None
    for kind, content in chunks(data):
        if kind == b"fcTL":
            area = struct.unpack(">IIIIIHHBB", content)
        elif kind in (b"IDAT", b"fdAT"):
            _, width, height, left, top, _, _, _, blend = area
            raw = zlib.decompress(content if kind == b"IDAT" else content[4:])
            for y in range(height):
                row = raw[y * (4 * width + 1):(y + 1) * (4 * width + 1)]
                assert row[0] == 0
                for x in range(width):
                    pixel = row[1 + 4 * x:5 + 4 * x]
                    if pixel[3] or not blend:
                        canvas[left + x, top + y] = tuple(pixel)
            frames.append(dict(canvas))
    return frames


def frame(rows):
    return len(rows[0]) // 3, len(rows), [bytearray(row) for row in rows]


class DocumentationTest(unittest.TestCase):
    def check(self, source, target):
        name, _, anchor = target.partition("#")
        path = (source.parent / name).resolve() if name else source
        self.assertTrue(path.exists(), f"{target} does not exist")
        if anchor:
            self.assertIn(anchor, anchors(path))

    def test_links(self):
        for page in PAGES:
            for target in links(page.read_text(encoding="utf-8")):
                if not re.match(r"https?://", target):
                    with self.subTest(page=str(page.relative_to(ROOT)), link=target):
                        self.check(page, target)

    def test_links_in_the_release_notes(self):
        found = [target[len(REPOSITORY):] for target in links((ROOT / ".github/release-notes.md").read_text())
                 if target.startswith(REPOSITORY)]
        self.assertTrue(found)
        for target in found:
            with self.subTest(target):
                self.check(ROOT / "README.md", target)

    def test_every_picture_is_used_and_described(self):
        text = "".join(page.read_text(encoding="utf-8") for page in PAGES)
        for image in IMAGES.iterdir():
            self.assertIn(f"images/{image.name}", text)
        for tag in re.findall(r"<img [^>]+>", text):
            self.assertRegex(tag, r'alt="[^"]+"')
        self.assertNotIn("![](", text)

    def test_pictures_are_small_enough(self):
        self.assertLess(sum(image.stat().st_size for image in IMAGES.iterdir()), MAX_IMAGES_BYTES)

    def test_script_creates_every_picture(self):
        names = {"live", "live-animation", *(part[0] for part in screenshots.PARTS),
                 *(phone[0] for phone in screenshots.PHONES)}
        self.assertEqual(names, {image.stem for image in IMAGES.iterdir()})


class PictureTest(unittest.TestCase):
    def test_reads_all_filters(self):
        rows = [bytes((x * 31 + y * 57) % 256 for x in range(12)) for y in range(5)]
        for size in (3, 4):
            raw, above = bytearray(), bytes(12)
            for method, row in enumerate(rows):
                raw.append(method)
                for i, value in enumerate(row):
                    left, corner = (row[i - size], above[i - size]) if i >= size else (0, 0)
                    up = above[i]
                    estimate = left + up - corner
                    paeth = min((left, up, corner), key=lambda guess: abs(estimate - guess))
                    raw.append((value - (0, left, up, (left + up) // 2, paeth)[method]) % 256)
                above = row
            header = struct.pack(">IIBBBBB", 12 // size, 5, 8, 2 if size == 3 else 6, 0, 0, 0)
            data = b"\x89PNG\r\n\x1a\n" + b"".join(screenshots.chunk(*part) for part in (
                (b"IHDR", header), (b"IDAT", zlib.compress(bytes(raw))), (b"IEND", b"")))
            expected = [b"".join(row[i:i + 3] for i in range(0, 12, size)) for row in rows]
            self.assertEqual((12 // size, 5, expected), screenshots.read_png(data))

    def test_animation_shows_every_frame(self):
        black, red, blue = b"\0\0\0", b"\xfc\0\0", b"\0\0\xfc"
        pictures = [[black * 4] * 3, [black * 4, black + red + black * 2, black * 4],
                    [black * 4, black + red + black * 2, black * 4],  # nothing changes
                    [blue + black * 3, black * 4, black * 3 + blue]]
        data = screenshots.write_animation([frame(rows) for rows in pictures], 40)
        expected = [{(x, y): (*row[3 * x:3 * x + 3], 255) for y, row in enumerate(rows) for x in range(4)}
                    for rows in pictures]
        self.assertEqual(expected, draw(data))
        parts = list(chunks(data))
        self.assertEqual((4, 0), struct.unpack(">II", dict(parts)[b"acTL"]))
        numbers = [struct.unpack(">I", content[:4])[0] for kind, content in parts if kind in (b"fcTL", b"fdAT")]
        self.assertEqual(list(range(7)), numbers)
        self.assertEqual({(40, 1000)}, {struct.unpack(">HH", content[20:24]) for kind, content in parts if kind == b"fcTL"})


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Creates the pictures of the web interface for the README and the documentation.

Starts Uniglow with an example show and simulated music, and takes pictures of
the real interface with Firefox. Never sends to real lights, never listens to
the computer and never touches the show of the person who runs it.

Uses only the Python standard library and an installed Firefox.

Usage: pio run -e native && scripts/screenshots.py [directory]
The environment variables UNIGLOW_BINARY and FIREFOX select other programs.
"""

import base64
import contextlib
import http.client
import json
import os
import pathlib
import re
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
BINARY = os.environ.get("UNIGLOW_BINARY", str(ROOT / ".pio/build/native/uniglow"))
FIREFOX = os.environ.get("FIREFOX", "firefox")
TIMEOUT = 30

BPM = 120
LOOP_BEATS = 8  # all effects of the animation repeat after this time
FRAMES = 48
ATTEMPTS = 20
ENERGY_SECONDS = 9  # until Uniglow has chosen the level of the energy
FRAME_MS = LOOP_BEATS * 60_000 // BPM // FRAMES


# --- Uniglow ---

@contextlib.contextmanager
def uniglow(data):
    """Runs Uniglow on a free port and returns the port."""
    process = subprocess.Popen(
        [BINARY, "--port", "0", "--data", str(data), "--dmx", "simulated"],
        env={**os.environ, "PULSE_SERVER": "unix:/does/not/exist", "UNIGLOW_SOUND_DEVICES": "/does/not/exist",
             "XDG_CONFIG_HOME": "/does/not/exist", "UNIGLOW_SYSTEM_CONFIG": "/does/not/exist"},
        stdout=subprocess.PIPE, text=True)
    try:
        for line in process.stdout:
            match = re.search(r"Open http://[^:]+:(\d+)", line)
            if match:
                yield int(match.group(1))
                return
        raise RuntimeError("Uniglow did not start")
    finally:
        process.send_signal(signal.SIGTERM)
        process.wait(TIMEOUT)
        process.stdout.close()


def create_beam_scene(api, name, target, base, beams=()):
    return api("POST", "/api/scenes", {
        "name": name, "parts": ["beam"], "fadeMs": 2000, "fadeBeats": 4, "gradients": [], "movements": [],
        "dimmers": [], "beams": [*beams], "targets": [{
            **target, "base": base, "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
            "dimmer": None, "dimmerOffset": 0}]})["id"]


def create_show(api):
    """Adds lights to the sample show, so that there is more to see."""
    api("PATCH", "/api/simulation", {"bpm": BPM, "level": 0.5, "silence": False})

    def copy(fixture, name, address):
        return api("POST", "/api/fixtures", {**api("GET", f"/api/fixtures/{fixture}"), "name": name, "address": address})["id"]

    def bar(name, address):
        fixture = api("POST", "/api/fixtures", {
            "name": name, "address": address, "footprint": 12, "shutterOpen": 255, "shutterClosed": 0,
            "sections": [{"name": ""}] * 4,
            "channels": [{"type": color, "channel": 3 * section + i, "section": section + 1}
                         for section in range(4) for i, color in enumerate(("red", "green", "blue"), 1)]})
        return [section["id"] for section in fixture["sections"]]

    # The live view shows them in this order.
    spots = [1, 2, copy(1, "Spot 3", 41), copy(1, "Spot 4", 45)]
    heads = [3, 4, copy(3, "Head 3", 51), copy(3, "Head 4", 64)]
    spots += bar("LED bar 1", 77) + bar("LED bar 2", 89)
    for group, fixtures in ((1, spots), (2, heads)):
        api("PUT", f"/api/groups/{group}", {**api("GET", f"/api/groups/{group}"), "fixtures": fixtures})

    fog = api("POST", "/api/fixtures", {
        "name": "Fog machine", "address": 120, "footprint": 1, "shutterOpen": 255, "shutterClosed": 0, "channels": []})
    api("POST", "/api/switches", {
        "name": "Fog", "mode": "momentary", "channels": [{"fixture": fog["id"], "channel": 1, "value": 200}]})

    # The movement of the animation ends where it started. Around the pan axis,
    # every second round would go backwards.
    circle = api("GET", "/api/scenes/7")
    circle["movements"][0].update(beatsPerCycle=LOOP_BEATS, center=[0, 55], size=[45, 45])
    api("PUT", "/api/scenes/7", circle)
    for scene in (2, 14, 7, 20):  # Ocean, Wave, Circle and Stars
        api("POST", "/api/layers", {"scene": scene})
    time.sleep(ENERGY_SECONDS)


def create_spot(api):
    """Adds a light with functions for its beam and a scene for it. Returns their ids."""
    functions = ("pan", "tilt", "dimmer", "shutter", "colorWheel", "gobo", "goboRotation", "prism", "zoom", "focus",
                 "iris")
    spot = api("POST", "/api/fixtures", {
        "name": "Profile spot", "address": 101, "footprint": len(functions), "shutterOpen": 255, "shutterClosed": 0,
        "beam": {"goboRotation": {"stop": 0, "low": 10, "high": 120}, "prism": {"low": 0, "high": 128},
                 "zoom": {"low": 0, "high": 255, "rest": 0.3}},
        "gobos": [{"name": name, "value": 20 * i} for i, name in enumerate(("Open", "Stars", "Rings", "Leaves"))],
        "channels": [{"type": name, "channel": i} for i, name in enumerate(functions, 1)]})["id"]
    scene = create_beam_scene(api, "Needles", {"fixture": spot}, {"zoom": 0.15, "gobo": "Stars", "prism": 1})
    usual = {"cyclesPerSecond": 0.1, "followsTempo": True, "spread": "same"}
    effect = create_beam_scene(api, "Kaleidoscope", {"fixture": spot}, {}, [
        {"function": "focus", "shape": "sine", "low": 0.2, "high": 0.8, "beatsPerCycle": 8, **usual},
        {"function": "gobo", "gobos": ["Stars", "Rings", "Leaves"], "order": "forward", "seed": 1,
         "beatsPerCycle": 4, **usual}])
    return {"spot": spot, "scene": scene, "effect": effect}


# --- Firefox ---

class Browser:
    """A Firefox without a window, controlled with its built-in Marionette protocol."""

    def __init__(self, directory):
        profile = pathlib.Path(directory)
        (profile / "user.js").write_text("".join(f"user_pref({json.dumps(name)}, {json.dumps(value)});\n" for name, value in {
            "marionette.port": 0,
            "intl.accept_languages": "en",
            "ui.prefersReducedMotion": 0,
            "image.animation_mode": "none",  # the mascot waves at its own pace
            "ui.useOverlayScrollbars": 1,
            # Firefox contacts nobody.
            "network.proxy.type": 1,
            "network.proxy.http": "127.0.0.1",
            "network.proxy.http_port": 9,
            "network.proxy.ssl": "127.0.0.1",
            "network.proxy.ssl_port": 9,
            "network.proxy.no_proxies_on": "localhost, 127.0.0.1",
        }.items()))
        self.process = subprocess.Popen(
            [FIREFOX, "--headless", "--marionette", "--remote-allow-system-access", "--no-remote",
             "--profile", str(profile)],
            # Without LC_ALL, numbers in inputs have the format of this computer. The other variable
            # replaces --remote-allow-system-access in newer versions of Firefox.
            env={**os.environ, "LC_ALL": "C.UTF-8", "MOZ_REMOTE_ALLOW_SYSTEM_ACCESS": "1"},
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        self.socket = None
        self.count = 0
        try:
            self.connect(profile / "MarionetteActivePort")
        except BaseException:
            self.close()
            raise

    def connect(self, port_file):
        end = time.monotonic() + TIMEOUT
        while not (port_file.exists() and port_file.read_text().strip()):
            if self.process.poll() is not None or time.monotonic() > end:
                raise RuntimeError("Firefox did not start")
            time.sleep(0.1)
        self.socket = socket.create_connection(("127.0.0.1", int(port_file.read_text())), TIMEOUT)
        self.stream = self.socket.makefile("rb")
        self.receive()  # the greeting
        self.command("WebDriver:NewSession", {})

    def close(self):
        if self.socket:
            self.stream.close()
            self.socket.close()
        self.process.terminate()
        self.process.wait(TIMEOUT)

    def receive(self):
        length = b""
        while not length.endswith(b":"):
            byte = self.stream.read(1)
            if not byte:
                raise RuntimeError("Firefox closed the connection")
            length += byte
        return json.loads(self.stream.read(int(length[:-1])))

    def command(self, name, parameters):
        self.count += 1
        message = json.dumps([0, self.count, name, parameters]).encode()
        self.socket.sendall(b"%d:%s" % (len(message), message))
        _, _, error, result = self.receive()
        if error:
            raise RuntimeError(f"{name}: {error['message']}")
        return result

    def run(self, script, *arguments):
        """Runs the body of an async function in the page and returns its result."""
        result = self.command("WebDriver:ExecuteAsyncScript", {
            "script": "const done = arguments[arguments.length - 1];"
                      f"(async (...args) => {{ {script} }})(...arguments)"
                      ".then((value) => done({ value }), (error) => done({ error: String(error) }));",
            "args": list(arguments)})["value"]
        if "error" in result:
            raise RuntimeError(result["error"])
        return result.get("value")

    def open(self, url, width, height, scale):
        """Opens a page and waits until it shows live data. The scale is the number of pixels per CSS pixel."""
        self.command("WebDriver:SetWindowRect", {"width": 1600, "height": 1200})
        # A window cannot be as narrow as a phone, but the page in it can.
        self.command("Marionette:SetContext", {"value": "chrome"})
        self.run("""
            Services.prefs.setCharPref('layout.css.devPixelsPerPx', String(args[2]));
            const { style } = gBrowser.selectedBrowser;
            for (const [name, size] of [['width', args[0]], ['height', args[1]]]) {
              style[`min-${name}`] = style[`max-${name}`] = `${size}px`;
            }""", width, height, scale)
        self.command("Marionette:SetContext", {"value": "content"})
        # Only the part after the # may differ, so load the page again in any case.
        self.command("WebDriver:Navigate", {"url": "about:blank"})
        self.command("WebDriver:Navigate", {"url": url})
        self.run("""
            while (document.body.classList.contains('offline') || !document.querySelector('#view > *')) {
              await new Promise((resolve) => setTimeout(resolve, 50));
            }
            await new Promise((resolve) => setTimeout(resolve, 1000));
            if (innerWidth !== args[0] || innerHeight !== args[1]) throw `wrong size: ${innerWidth} x ${innerHeight}`;
            document.activeElement.blur();""", width, height)

    def scroll(self, selector):
        """Moves an element to the top, with a small margin."""
        self.run("""
            const { top } = document.querySelector(args[0]).getBoundingClientRect();
            scrollBy({ top: top - 16, behavior: 'instant' });
            await new Promise((resolve) => setTimeout(resolve, 200));""", selector)

    def picture(self):
        return base64.b64decode(self.command("WebDriver:TakeScreenshot", {"full": False})["value"])


# --- Pictures ---

def read_png(data):
    """Returns width, height and the rows of a PNG file as RGB. Reads what Firefox writes."""
    position, packed = 8, b""
    while position < len(data):
        length, kind = struct.unpack(">I4s", data[position:position + 8])
        content = data[position + 8:position + 8 + length]
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(">IIBBBBB", content)
        elif kind == b"IDAT":
            packed += content
        position += length + 12
    if depth != 8 or color not in (2, 6) or interlace:
        raise ValueError("unexpected PNG format")
    size = 3 if color == 2 else 4
    raw = zlib.decompress(packed)
    stride = width * size
    rows, above = [], bytearray(stride)
    for y in range(height):
        start = y * (stride + 1)
        method, row = raw[start], bytearray(raw[start + 1:start + 1 + stride])
        for i in range(stride if method else 0):
            left = row[i - size] if i >= size else 0
            up = above[i]
            if method == 1:
                guess = left
            elif method == 2:
                guess = up
            elif method == 3:
                guess = (left + up) // 2
            else:
                corner = above[i - size] if i >= size else 0
                distances = [(abs(up - corner), 0, left), (abs(left - corner), 1, up),
                             (abs(left + up - 2 * corner), 2, corner)]
                guess = min(distances)[2]
            row[i] = (row[i] + guess) & 255
        rows.append(row)
        above = row
    if size == 4:
        for y, row in enumerate(rows):
            rgb = bytearray(width * 3)
            for i in range(3):
                rgb[i::3] = row[i::4]
            rows[y] = rgb
    return width, height, rows


def chunk(kind, content):
    return struct.pack(">I", len(content)) + kind + content + struct.pack(">I", zlib.crc32(kind + content))


def write_animation(frames, frame_ms):
    """Returns an animated PNG that repeats forever. Each frame is (width, height, rows) in RGB.

    Frames after the first one only contain the area that has changed, and there
    only the changed pixels. The others are transparent, which packs much better.
    """
    width, height, _ = frames[0]
    # Slightly fewer colors are not visible and save a lot of space.
    fewer = bytes(min(255, (value + 2) // 4 * 4) for value in range(256))
    result = [b"\x89PNG\r\n\x1a\n", chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)),
              chunk(b"acTL", struct.pack(">II", len(frames), 0))]
    sequence = 0
    before = None
    for _, _, rows in frames:
        rows = [row.translate(fewer) for row in rows]
        left, top, right, bottom = 0, 0, width, height
        if before:
            changed = [y for y in range(height) if rows[y] != before[y]]
            top, bottom = (changed[0], changed[-1] + 1) if changed else (0, 1)
            columns = [x for y in changed for x in range(width) if rows[y][3 * x:3 * x + 3] != before[y][3 * x:3 * x + 3]]
            left, right = (min(columns), max(columns) + 1) if columns else (0, 1)
        raw = bytearray()
        for y in range(top, bottom):
            raw.append(0)
            for x in range(left, right):
                pixel = rows[y][3 * x:3 * x + 3]
                raw += b"\0\0\0\0" if before and pixel == before[y][3 * x:3 * x + 3] else pixel + b"\xff"
        # Dispose nothing. Replace the first frame, and draw the others over it.
        result.append(chunk(b"fcTL", struct.pack(">IIIIIHHBB", sequence, right - left, bottom - top, left, top,
                                                 frame_ms, 1000, 0, 1 if before else 0)))
        sequence += 1
        packed = zlib.compress(bytes(raw), 9)
        if before:
            result.append(chunk(b"fdAT", struct.pack(">I", sequence) + packed))
            sequence += 1
        else:
            result.append(chunk(b"IDAT", packed))
        before = rows
    result.append(chunk(b"IEND", b""))
    return b"".join(result)


def record(browser):
    """Records the live view and returns the pictures of one loop.

    Taking a picture is too slow for live data. So this first records what the
    interface shows, and then takes a picture of each recorded moment.
    """
    for _ in range(ATTEMPTS):
        # On a busy computer, the live data can pause. The lights always move, so
        # two equal moments in a row are such a pause.
        if browser.run("""
            const parts = ['.stage', '#tools'];
            window.recorded = [];
            const start = performance.now();
            for (let i = 0; i < args[0]; ++i) {
              while (performance.now() - start < i * args[1]) await new Promise(requestAnimationFrame);
              const moment = parts.map((part) => document.querySelector(part).cloneNode(true));
              if (i > 0 && moment[0].isEqualNode(window.recorded[i - 1][0])) return false;
              // The copy would start the flash of the beat again.
              const beat = moment[1].querySelector('.beat');
              beat.classList.remove('hit');
              beat.style.scale = getComputedStyle(document.querySelector('.beat')).scale;
              window.recorded.push(moment);
            }
            // The interface continues with the old page, which is no longer visible.
            document.body.replaceWith(document.body.cloneNode(true));
            window.show = async (i) => {
              parts.forEach((part, j) => { document.querySelector(part).replaceWith(window.recorded[i][j]); });
              await new Promise(requestAnimationFrame);
            };
            return true;""", FRAMES, FRAME_MS):
            break
    else:
        raise RuntimeError("the live data pauses too often, try again when the computer is less busy")
    frames = []
    for i in range(FRAMES):
        browser.run("await window.show(args[0]);", i)
        frames.append(read_png(browser.picture()))
    return frames


# The live view in a wide window, for the animation and as a still picture.
LIVE = ("live", 1280, 1099)

# Parts of the interface without its bars: name, address, height, and the element at the top.
PART_WIDTH = 640
PARTS = [
    ("scenes", "live", 600, "#view .colors"),
    ("movement", "scenes/17", 600, ".preview"),
    ("music", "audio", 400, "#view .panel:nth-of-type(3)"),
    ("automatic", "scenes/17", 400, "#view .panel:nth-last-of-type(2)"),
    ("light-search", "fixtures/new", 560, "#view input"),
    ("fixture", "fixtures/3", 560, "#view .panel:nth-of-type(2)"),
    ("dmx", "dmx", 560, "#view > *"),
    ("beam", "fixtures/{spot}", 560, ".channels li:nth-of-type(7)"),
    ("gobos", "fixtures/{spot}", 440, ".channels li:nth-of-type(6)"),
    ("beam-scene", "scenes/{scene}", 680, ".panel:has(.setting)"),
    ("beam-effect", "scenes/{effect}", 620, ".setting[data-key=gobo]"),
]

# The whole interface on a phone.
PHONE = (390, 730)
PHONES = [
    ("phone-live", "live", None),
    ("phone-scenes", "live", "#view .colors"),
    ("phone-editor", "scenes/17", ".preview"),
]


def take_pictures(browser, address, api):
    """Yields the name and the content of each picture."""
    view, width, height = LIVE
    browser.open(address + view, width, height, 1.5)
    yield "live", browser.picture()
    browser.open(address + view, width, height, 0.75)
    yield "live-animation", write_animation(record(browser), FRAME_MS)
    for name, view, height, top in PARTS:
        # Only for its own picture, so that it is not in the others.
        spot = create_spot(api) if "{" in view else None
        browser.open(address + view.format(**(spot or {})), PART_WIDTH, height, 2)
        browser.run("for (const bar of document.querySelectorAll('header, footer')) bar.style.display = 'none';")
        if spot:
            browser.run("document.querySelector(`.beam[data-function=${args[0]}]`)?.toggleAttribute('open', true);",
                        "gobo" if name == "gobos" else "zoom")
        if name == "light-search":
            browser.run("""
                const input = document.querySelector('#view input');
                input.value = 'par 64';
                input.dispatchEvent(new Event('input'));""")
        browser.scroll(top)
        yield name, browser.picture()
        if spot:
            for kind in ("scene", "effect"):
                api("DELETE", f"/api/scenes/{spot[kind]}")
            api("DELETE", f"/api/fixtures/{spot['spot']}")
    api("PATCH", "/api/state", {"automatic": True})
    for name, view, top in PHONES:
        browser.open(address + view, *PHONE, 2)
        if top:
            browser.scroll(top)
        yield name, browser.picture()


def main():
    target = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / "docs/images")
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as data, tempfile.TemporaryDirectory() as profile, uniglow(data) as port:
        def api(method, path, body=None):
            connection = http.client.HTTPConnection("127.0.0.1", port, timeout=TIMEOUT)
            try:
                connection.request(method, path, None if body is None else json.dumps(body),
                                   {"Content-Type": "application/json"})
                response = connection.getresponse()
                content = json.loads(response.read())
                if response.status >= 300:
                    raise RuntimeError(f"{method} {path}: {content}")
                return content
            finally:
                connection.close()

        create_show(api)
        browser = Browser(profile)
        try:
            for name, content in take_pictures(browser, f"http://localhost:{port}/#/", api):
                (target / f"{name}.png").write_bytes(content)
                print(f"{name}.png: {len(content) // 1024} KB")
        finally:
            browser.close()


if __name__ == "__main__":
    main()

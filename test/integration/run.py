#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Starts the real native program on a free port and tests it from outside.

Uses only the Python standard library.

Usage: test/integration/run.py [unittest options]
The environment variable UNIGLOW_BINARY selects another program.
"""

import gzip
import http.client
import json
import os
import pathlib
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unittest

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from embed_web import strip_comments  # noqa: E402
from pulse_server import PulseServer  # noqa: E402

BINARY = os.environ.get("UNIGLOW_BINARY", str(ROOT / ".pio/build/native/uniglow"))
TIMEOUT = 5
# Never reads the configuration of the person who runs the tests.
os.environ["XDG_CONFIG_HOME"] = "/does/not/exist"
os.environ["UNIGLOW_SYSTEM_CONFIG"] = "/does/not/exist"


class Program:
    """A running Uniglow."""

    def __init__(self, data, *arguments, audio="/does/not/exist"):
        # Never listens to the computer that runs the tests or sends to its lights.
        self.process = subprocess.Popen(
            [BINARY, "--port", "0", "--data", str(data), "--dmx", "simulated", *arguments],
            env={**os.environ, "PULSE_SERVER": f"unix:{audio}",
                 "UNIGLOW_SOUND_DEVICES": "/does/not/exist"},
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        self.output = ""
        for line in self.process.stdout:
            self.output += line
            match = re.search(r"Open http://[^:]+:(\d+)", line)
            if match:
                self.port = int(match.group(1))
                return
        raise RuntimeError("Uniglow did not start: " + self.process.stderr.read())

    def stop(self, number=signal.SIGTERM):
        self.process.send_signal(number)
        code = self.process.wait(TIMEOUT)
        self.process.stdout.close()
        self.process.stderr.close()
        return code


class Events:
    """A connection to the live events."""

    def __init__(self, port, path="/api/events"):
        self.connection = http.client.HTTPConnection("127.0.0.1", port, timeout=TIMEOUT)
        self.connection.request("GET", path)
        self.response = self.connection.getresponse()

    def read(self):
        name = data = None
        while True:
            line = self.response.readline().decode().rstrip("\n")
            if line.startswith("event: "):
                name = line[7:]
            elif line.startswith("data: "):
                data = json.loads(line[6:])
            elif not line:
                return name, data

    def wait_for(self, name, accept=lambda data: True):
        end = time.monotonic() + TIMEOUT
        while time.monotonic() < end:
            event, data = self.read()
            if event == name and accept(data):
                return data
        raise AssertionError(f"no matching event {name}")

    def close(self):
        self.response.close()
        self.connection.close()


class ReferenceTimer:
    """Counts frames like the render thread, but without Uniglow.

    A busy or virtual machine wakes programs late, and the render thread then
    skips frames on purpose. This shows how many frames the machine allows.
    """

    FRAME_TIME = 0.025

    def __enter__(self):
        self.ticks = 0
        self.stopped = False
        self.thread = threading.Thread(target=self.run)
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.stopped = True
        self.thread.join()

    def run(self):
        next_tick = time.monotonic()
        while not self.stopped:
            self.ticks += 1
            now = time.monotonic()
            next_tick = max(next_tick + self.FRAME_TIME, now)
            time.sleep(next_tick - now)


class ServerTest(unittest.TestCase):
    arguments = ()

    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.root = pathlib.Path(cls.directory.name).resolve()
        web = cls.root / "web"
        (web / "js").mkdir(parents=True)
        (web / "index.html").write_text("<!doctype html><title>Uniglow</title>")
        (web / "js/app.js").write_text("export {};")
        (web / "notes.txt").write_text("secret")
        (web / ".hidden.js").write_text("secret")
        (cls.root / "outside.js").write_text("secret")
        (web / "link.js").symlink_to(cls.root / "outside.js")
        (web / "inside.js").symlink_to(web / "js/app.js")
        (web / "folder.js").mkdir()
        (cls.root / "web-other").mkdir()
        (cls.root / "web-other/a.js").write_text("secret")
        (web / "sibling").symlink_to(cls.root / "web-other")
        cls.web = web
        cls.program = Program(cls.root / "data", "--web", str(web), *cls.arguments)
        cls.port = cls.program.port

    @classmethod
    def tearDownClass(cls):
        code = cls.program.stop()
        cls.directory.cleanup()
        assert code == 0, f"exit code {code}"

    def request(self, method, path, body=None, headers=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=TIMEOUT)
        headers = dict(headers or {})
        if body is not None:
            headers.setdefault("Content-Type", "application/json")
            if not isinstance(body, (str, bytes)):
                body = json.dumps(body)
        try:
            connection.request(method, path, body, headers)
            response = connection.getresponse()
            return response, response.read()
        finally:
            connection.close()

    def api(self, method, path, body=None, status=200):
        response, content = self.request(method, path, body)
        self.assertEqual(status, response.status, content)
        self.assertEqual("application/json", response.getheader("Content-Type"))
        return json.loads(content)

    def events(self, path="/api/events"):
        events = Events(self.port, path)
        self.addCleanup(events.close)
        return events

    def raw(self, data):
        """Sends bytes and returns everything until the server closes."""
        with socket.create_connection(("127.0.0.1", self.port), TIMEOUT) as client:
            client.sendall(data)
            return self.read_all(client)

    @staticmethod
    def read_all(client):
        result = b""
        while chunk := client.recv(65536):
            result += chunk
        return result


class StaticFilesTest(ServerTest):
    def test_serves_files_with_security_headers(self):
        for path in ("/", "/index.html", "/?x=1"):
            response, content = self.request("GET", path)
            self.assertEqual(200, response.status)
            self.assertIn(b"Uniglow", content)
            self.assertEqual("text/html; charset=utf-8", response.getheader("Content-Type"))
            self.assertIn("default-src 'none'", response.getheader("Content-Security-Policy"))
            self.assertEqual("nosniff", response.getheader("X-Content-Type-Options"))
        response, _ = self.request("GET", "/js/app.js")
        self.assertEqual("text/javascript; charset=utf-8", response.getheader("Content-Type"))
        self.assertEqual(200, self.request("GET", "/inside.js")[0].status)

    def test_changes_are_visible_at_once(self):
        path = self.web / "live.css"
        for content in ("a{}", "b{color:red}"):
            path.write_text(content)
            self.assertEqual(content.encode(), self.request("GET", "/live.css")[1])

    def test_head_has_no_body(self):
        answer = self.raw(b"HEAD / HTTP/1.1\r\nHost: localhost:%d\r\nConnection: close\r\n\r\n"
                          % self.port)
        self.assertTrue(answer.startswith(b"HTTP/1.1 200 "))
        self.assertIn(b"Content-Length: 37\r\n", answer)
        self.assertTrue(answer.endswith(b"\r\n\r\n"))

    def test_nothing_else_is_reachable(self):
        for path in ("/missing.js", "/../outside.js", "/js/../../outside.js", "/%2e%2e/outside.js",
                     "/..%2foutside.js", "/js/..", "//outside.js", "/js//app.js", "/js/", "/js",
                     "/link.js", "/sibling/a.js", "/folder.js", "/notes.txt", "/.hidden.js",
                     "/js/app.js%00.css", "/js\\app.js", "/js/./app.js",
                     str(self.root / "outside.js")):
            response, content = self.request("GET", path)
            self.assertEqual(404, response.status, path)
            self.assertNotIn(b"secret", content)

    def test_files_are_read_only(self):
        self.assertEqual(405, self.request("DELETE", "/index.html")[0].status)


class ApiTest(ServerTest):
    def test_changes_the_state(self):
        scenes = self.api("GET", "/api/scenes")
        self.assertEqual(24, len(scenes))
        self.api("PATCH", "/api/state", {"master": 0.5, "blackout": False})
        state = self.api("POST", "/api/layers", {"scene": 2, "group": 2})
        self.assertEqual([1, 1, 2, 2], [layer[1] for layer in state["layers"]])
        self.assertEqual(0.5, state["master"])
        state = self.api("POST", "/api/layers", {"scene": 1})
        self.api("POST", "/api/layers", {"scene": 99}, 404)
        self.assertEqual(state, self.api("GET", "/api/state"))
        self.assertTrue(state["savesShow"])
        self.assertEqual("simulated", state["dmx"])

    def test_rejects_invalid_requests(self):
        before = self.api("GET", "/api/state")
        for status, body in ((400, "{"), (400, {"master": 2}), (400, {"scene": 1}),
                             (400, {"other": 1}), (400, "[" * 1000)):
            self.assertIn("code", self.api("PATCH", "/api/state", body, status)["error"])
        self.api("GET", "/api/other", status=404)
        self.api("DELETE", "/api/state", status=405)
        response, _ = self.request("PATCH", "/api/state", '{"blackout":true}',
                                   {"Content-Type": "text/plain"})
        self.assertEqual(415, response.status)
        self.assertEqual(before, self.api("GET", "/api/state"))

    def test_connection_is_reused(self):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=TIMEOUT)
        self.addCleanup(connection.close)
        connection.connect()
        client = connection.sock
        for _ in range(20):
            connection.request("GET", "/api/state")
            self.assertIn(b"layers", connection.getresponse().read())
            self.assertIs(client, connection.sock)

    def test_pipelined_and_split_requests(self):
        body = b'{"speed":2}'
        one = (b"PATCH /api/state HTTP/1.1\r\nHost: localhost:%d\r\n"
               b"Content-Type: application/json\r\nContent-Length: %d\r\n\r\n%s"
               % (self.port, len(body), body))
        last = b"GET /api/state HTTP/1.1\r\nHost: localhost:%d\r\nConnection: close\r\n\r\n" % self.port
        self.assertEqual(4, self.raw(one * 3 + last).count(b"HTTP/1.1 200 "))
        with socket.create_connection(("127.0.0.1", self.port), TIMEOUT) as client:
            client.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
            for i in range(len(one + last)):
                client.sendall((one + last)[i:i + 1])
            self.assertEqual(2, self.read_all(client).count(b"HTTP/1.1 200 "))


class SecurityTest(ServerTest):
    def test_foreign_hosts_and_origins_are_rejected(self):
        good = f"localhost:{self.port}"
        self.assertEqual(200, self.request("GET", "/api/state", headers={"Host": good})[0].status)
        for host in ("evil.example", f"evil.example:{self.port}", "localhost",
                     f"192.168.1.5:{self.port}"):
            for path in ("/", "/api/state", "/api/events"):
                response, _ = self.request("GET", path, headers={"Host": host})
                self.assertEqual(403, response.status, host)
        for origin, status in ((f"http://{good}", 200), ("http://evil.example", 403), ("null", 403)):
            response, _ = self.request("PATCH", "/api/state", {"speed": 1},
                                       {"Host": good, "Origin": origin})
            self.assertEqual(status, response.status, origin)

    def test_oversized_and_ambiguous_requests(self):
        head = b"POST /api/state HTTP/1.1\r\nHost: localhost:%d\r\n" % self.port
        for status, data in ((431, head + b"X: " + b"x" * 9000),
                             (413, head + b"Content-Length: 32769\r\n\r\n" + b"x" * 32769),
                             (400, head + b"Content-Length: 1\r\nContent-Length: 2\r\n\r\nx"),
                             (501, head + b"Transfer-Encoding: chunked\r\n\r\n0\r\n\r\n"),
                             (400, b"\x16\x03\x01\x02\x00\x01\r\n\r\n")):
            answer = self.raw(data)
            self.assertTrue(answer.startswith(b"HTTP/1.1 %d " % status), answer[:80])

    def test_only_reachable_from_this_computer(self):
        listening = subprocess.run(["ss", "-Hltn", f"sport = :{self.port}"], capture_output=True,
                                   text=True, check=True).stdout
        self.assertIn(f"127.0.0.1:{self.port}", listening)
        self.assertEqual(1, len(listening.splitlines()))


class LimitsTest(ServerTest):
    def test_too_many_connections_do_not_stop_the_server(self):
        clients = [socket.create_connection(("127.0.0.1", self.port), TIMEOUT) for _ in range(40)]
        try:
            self.assertTrue(clients[-1].recv(100).startswith(b"HTTP/1.1 503 "))
        finally:
            for client in clients:
                client.close()
        time.sleep(0.1)
        self.api("GET", "/api/state")

    def test_too_many_event_streams(self):
        streams = [self.events() for _ in range(17)]
        self.assertEqual([200] * 16 + [503], [stream.response.status for stream in streams])
        self.api("GET", "/api/state")
        for stream in streams:
            stream.close()

    def test_slow_requests_time_out(self):
        with socket.create_connection(("127.0.0.1", self.port), 15) as client:
            start = time.monotonic()
            client.sendall(b"GET / HTTP/1.1\r\n")
            self.assertEqual(b"", client.recv(100))
            self.assertLess(time.monotonic() - start, 8)


class EventsTest(ServerTest):
    def test_all_browsers_see_the_same_state(self):
        first, second = self.events(), self.events()
        self.assertEqual("state", first.read()[0])
        self.assertEqual("text/event-stream", first.response.getheader("Content-Type"))
        for scene in (2, 3, 1):
            self.api("PATCH", "/api/state", {"master": scene / 4})
            self.api("POST", "/api/layers", {"scene": scene})
            for events in (first, second):
                state = events.wait_for("state", lambda data: data["layers"][0][1] == scene)
                self.assertEqual(scene / 4, state["master"])

    def test_frames_show_blackout(self):
        events = self.events()
        self.api("PATCH", "/api/state", {"master": 1, "blackout": False})
        frame = events.wait_for("frame", lambda data: data["fixtures"][0][1] > 0)
        self.assertEqual(4, len(frame["fixtures"]))
        self.api("PATCH", "/api/state", {"blackout": True})
        events.wait_for("frame", lambda data: all(f[1] == 0 for f in data["fixtures"]))
        self.api("PATCH", "/api/state", {"blackout": False})

    def test_slow_browsers_do_not_slow_down_rendering(self):
        slow = [self.events() for _ in range(5)]  # never read
        events = self.events()
        first = events.wait_for("frame")
        with ReferenceTimer() as reference:
            start, first_tick = time.monotonic(), reference.ticks
            while time.monotonic() - start < 3:
                self.api("PATCH", "/api/state", {"speed": 1})
                last = events.wait_for("frame")
            seconds, ticks = time.monotonic() - start, reference.ticks - first_tick
        rate = (last["frame"] - first["frame"]) / seconds
        self.assertAlmostEqual(ticks / seconds, rate, delta=3)
        for stream in slow:
            stream.close()


    def test_edits_reach_other_browsers(self):
        events = self.events()
        before = events.wait_for("state")["revisions"]
        scene = self.api("GET", "/api/scenes/3")
        scene["name"] = "Bühne 🎭"
        self.assertEqual(scene["name"], self.api("PUT", "/api/scenes/3", scene)["name"])
        after = events.wait_for("state", lambda data: data["revisions"] != before)["revisions"]
        self.assertGreater(after["scenes"], before["scenes"])
        self.assertEqual(after["fixtures"], before["fixtures"])

    def test_dmx_channels(self):
        self.api("PATCH", "/api/state", {"master": 1, "blackout": False})
        events = self.events("/api/events/dmx")
        channels = bytes.fromhex(events.wait_for("dmx", lambda data: data.startswith("ff")))
        self.assertEqual(512, len(channels))
        self.assertEqual(bytes(512 - 36), channels[36:])

    def test_fixed_channels_ignore_blackout(self):
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Bar", "address": 511, "footprint": 2, "shutterOpen": 255, "shutterClosed": 0,
            "channels": [{"type": "dimmer", "channel": 1},
                         {"type": "fixed", "channel": 2, "value": 171}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        self.addCleanup(self.api, "PATCH", "/api/state", {"blackout": False})
        self.api("PATCH", "/api/state", {"blackout": True})
        events = self.events("/api/events/dmx")
        # The first channel is the dimmer of the first spot.
        events.wait_for("dmx", lambda data: data.startswith("00") and data.endswith("00ab"))

    def test_filters(self):
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Wash", "address": 509, "footprint": 4, "shutterOpen": 255, "shutterClosed": 0,
            "channels": [{"type": "dimmer", "channel": 1}, {"type": "cyan", "channel": 2},
                         {"type": "magenta", "channel": 3}, {"type": "yellow", "channel": 4}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        listed = next(entry for entry in self.api("GET", "/api/fixtures") if entry["id"] == fixture["id"])
        self.assertEqual(["dimmer", "cyan", "magenta", "yellow"], listed["channels"])
        scene = self.api("POST", "/api/scenes", {
            "name": "Red", "parts": ["color", "brightness"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [], "targets": [{
                "fixture": fixture["id"], "base": {"dimmer": 1, "red": 1},
                "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                "dimmer": None, "dimmerOffset": 0}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        self.addCleanup(self.api, "PATCH", "/api/state", {"blackout": False})
        self.api("PATCH", "/api/state", {"master": 1, "blackout": False})
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        events = self.events("/api/events/dmx")
        events.wait_for("dmx", lambda data: data.endswith("ff00ffff"))
        self.api("PATCH", "/api/state", {"blackout": True})
        events.wait_for("dmx", lambda data: data.endswith("0000ffff"))

    def test_beam_without_a_scene(self):
        body = {
            "name": "Spot", "address": 509, "footprint": 4, "shutterOpen": 255, "shutterClosed": 0,
            "beam": {"zoom": {"low": 200, "high": 100, "rest": 1},
                     "goboRotation": {"low": 130, "high": 189, "stop": 191}},
            "channels": [{"type": "dimmer", "channel": 1}, {"type": "zoom", "channel": 2},
                         {"type": "goboRotation", "channel": 3}, {"type": "iris", "channel": 4}]}
        fixture = self.api("POST", "/api/fixtures", body, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        self.assertEqual({**body["beam"], "iris": {"low": 255, "high": 0}},
                         self.api("GET", f"/api/fixtures/{fixture['id']}")["beam"])
        self.addCleanup(self.api, "PATCH", "/api/state", {"blackout": False})
        events = self.events("/api/events/dmx")
        for blackout in (False, True):
            self.api("PATCH", "/api/state", {"blackout": blackout})
            events.wait_for("dmx", lambda data: data.endswith("0064bf00"))
        # Without a zoom, the one of the fixture stays.
        scene = self.api("POST", "/api/scenes", {
            "name": "Closed", "parts": ["beam"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [], "targets": [{
                "fixture": fixture["id"], "base": {"iris": 0, "goboRotation": 1},
                "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                "dimmer": None, "dimmerOffset": 0}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        events.wait_for("dmx", lambda data: data.endswith("0064bdff"))
        self.api("POST", "/api/layers", {"clear": "beam"})
        events.wait_for("dmx", lambda data: data.endswith("0064bf00"))

    def test_gobos_with_names(self):
        ids = []
        for address, value in ((509, 30), (511, 200)):
            fixture = self.api("POST", "/api/fixtures", {
                "name": "Spot", "address": address, "footprint": 2, "shutterOpen": 255, "shutterClosed": 0,
                "gobos": [{"name": "Open", "value": 0}, {"name": "Blätter", "value": value}],
                "channels": [{"type": "dimmer", "channel": 1}, {"type": "gobo", "channel": 2}]}, 201)
            self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
            ids.append(fixture["id"])
        self.assertIn({"fixture": ids[1], "gobos": [["Open", 0], ["Blätter", 200]]}, self.api("GET", "/api/gobos"))
        # The same name has another value for each light.
        scene = self.api("POST", "/api/scenes", {
            "name": "Forest", "parts": ["beam"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [], "targets": [{
                "fixture": fixture, "base": {"gobo": "Blätter"},
                "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                "dimmer": None, "dimmerOffset": 0} for fixture in ids]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        self.assertEqual({"gobo": "Blätter"}, scene["targets"][0]["base"])
        events = self.events("/api/events/dmx")
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        events.wait_for("dmx", lambda data: (data[-6:-4], data[-2:]) == ("1e", "c8"))

    def test_beam_effects(self):
        """The focus moves in a wave while the gobos change."""
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Spot", "address": 510, "footprint": 3, "shutterOpen": 255, "shutterClosed": 0,
            "gobos": [{"name": "Stars", "value": 30}, {"name": "Rings", "value": 60}],
            "channels": [{"type": "dimmer", "channel": 1}, {"type": "gobo", "channel": 2},
                         {"type": "focus", "channel": 3}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        usual = {"cyclesPerSecond": 0.1, "followsTempo": True, "spread": "same"}
        scene = self.api("POST", "/api/scenes", {
            "name": "Forest", "parts": ["beam"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [],
            "beams": [{"function": "gobo", "gobos": ["Stars", "Rings", 90], "order": "forward", "seed": 1, **usual,
                       "beatsPerCycle": 2},
                      {"function": "focus", "shape": "sine", "low": 0.2, "high": 0.8, **usual, "beatsPerCycle": 4}],
            "targets": [{"fixture": fixture["id"], "base": {},
                         "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                         "dimmer": None, "dimmerOffset": 0}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        self.assertEqual(["Stars", "Rings", 90], scene["beams"][0]["gobos"])
        events = self.events("/api/events/dmx")
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        gobos, focus = [], set()

        def watch(data):
            gobo = int(data[-4:-2], 16)
            if gobo != 0 or gobos:  # the scene is running
                if not gobos or gobos[-1] != gobo:
                    gobos.append(gobo)
                focus.add(int(data[-2:], 16))
            return len(gobos) >= 4

        events.wait_for("dmx", watch)
        first = [30, 60, 90].index(gobos[0])
        self.assertEqual([(30, 60, 90)[(first + i) % 3] for i in range(4)], gobos)
        # From 20 to 80 %. How many values there are depends on when the events come.
        self.assertTrue(51 <= min(focus) <= 60, focus)
        self.assertTrue(195 <= max(focus) <= 204, focus)
        self.assertTrue(any(100 <= value <= 155 for value in focus), focus)

    def test_dimmer_range(self):
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Spot", "address": 512, "footprint": 1, "shutterOpen": 255, "shutterClosed": 0,
            "dimmerOff": 3, "dimmerLow": 8, "dimmerHigh": 134,
            "channels": [{"type": "dimmer", "channel": 1}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        self.assertEqual([3, 8, 134], [fixture[key] for key in ("dimmerOff", "dimmerLow", "dimmerHigh")])
        scene = self.api("POST", "/api/scenes", {
            "name": "Bright", "parts": ["brightness"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [], "targets": [{
                "fixture": fixture["id"], "base": {"dimmer": 1},
                "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                "dimmer": None, "dimmerOffset": 0}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        self.addCleanup(self.api, "PATCH", "/api/state", {"blackout": False})
        self.api("PATCH", "/api/state", {"master": 1, "blackout": False})
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        events = self.events("/api/events/dmx")
        events.wait_for("dmx", lambda data: data.endswith("86"))
        self.api("PATCH", "/api/state", {"blackout": True})
        events.wait_for("dmx", lambda data: data.endswith("03"))

    def test_held_switch_goes_off_when_the_browser_is_gone(self):
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Fog machine", "address": 512, "footprint": 1, "shutterOpen": 255,
            "shutterClosed": 0, "channels": []}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        switch = self.api("POST", "/api/switches", {
            "name": "Fog", "mode": "momentary",
            "channels": [{"fixture": fixture["id"], "channel": 1, "value": 200}]}, 201)["id"]
        self.addCleanup(self.api, "DELETE", f"/api/switches/{switch}")
        path = f"/api/switches/{switch}/state"
        self.api("PUT", path, {"state": "on"})
        for _ in range(5):  # longer than without "hold"
            time.sleep(0.5)
            self.assertEqual([switch], self.api("PUT", path, {"state": "hold"})["switchesOn"])
        end = time.monotonic() + TIMEOUT
        while self.api("GET", "/api/state")["switchesOn"]:
            self.assertLess(time.monotonic(), end)
            time.sleep(0.05)
        self.assertEqual([], self.api("PUT", path, {"state": "hold"})["switchesOn"])

    def test_sections_are_controlled_separately(self):
        fixture = self.api("POST", "/api/fixtures", {
            "name": "Bar", "address": 510, "footprint": 3, "shutterOpen": 255, "shutterClosed": 0,
            "sections": [{"name": ""}, {"name": ""}],
            "channels": [{"type": "dimmer", "channel": 1},
                         {"type": "red", "channel": 2, "section": 1},
                         {"type": "red", "channel": 3, "section": 2}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/fixtures/{fixture['id']}")
        scene = self.api("POST", "/api/scenes", {
            "name": "Second", "parts": ["color", "brightness"], "fadeMs": 0, "fadeBeats": 0,
            "gradients": [], "movements": [], "dimmers": [], "targets": [{
                "fixture": fixture["sections"][1]["id"], "base": {"dimmer": 1, "red": 1},
                "gradient": None, "gradientOffset": 0, "movement": None, "movementOffset": 0,
                "dimmer": None, "dimmerOffset": 0}]}, 201)
        self.addCleanup(self.api, "DELETE", f"/api/scenes/{scene['id']}")
        events = self.events("/api/events/dmx")
        self.api("PATCH", "/api/state", {"master": 1, "blackout": False})
        self.api("POST", "/api/layers", {"scene": scene["id"]})
        events.wait_for("dmx", lambda data: data.endswith("ff00ff"))

    def test_simulated_music(self):
        events = self.events()
        self.api("PATCH", "/api/simulation", {"bpm": 200, "silence": False})
        first = events.wait_for("frame", lambda data: data["audio"]["bpm"] == 200)["audio"]
        events.wait_for("frame", lambda data: data["audio"]["beats"] >= first["beats"] + 2)
        self.api("PATCH", "/api/simulation", {"silence": True})
        events.wait_for("frame", lambda data: data["audio"]["silence"])


class AudioTest(ServerTest):
    """Listens to a simulated audio service."""

    LINE = {"id": "line", "name": "Line in", "kind": "input"}
    SPEAKERS = {"id": "out.monitor", "name": "Speakers", "kind": "playback"}

    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.root = pathlib.Path(cls.directory.name)
        cls.socket = cls.root / "native"
        cls.start_program()

    @classmethod
    def start_program(cls):
        cls.program = Program(cls.root / "data", audio=cls.socket)
        cls.port = cls.program.port

    def setUp(self):
        self.server = PulseServer(self.socket)
        self.server.sources = {"line": ("Line in", None, 0.1),
                               "out.monitor": ("Monitor of Speakers", 3, 1)}
        self.server.start()
        self.addCleanup(lambda: self.server.listener and self.server.stop())
        self.addCleanup(self.api, "PUT", "/api/audio/source", {"id": None})
        self.wait_for_state(lambda state: self.sources()["service"] == "running")

    def sources(self):
        result = self.api("GET", "/api/audio/sources")
        del result["revision"]
        return result

    def select(self, source, status=200):
        return self.api("PUT", "/api/audio/source", {"id": source}, status)

    def wait_for_state(self, accept):
        end = time.monotonic() + 2 * TIMEOUT
        while time.monotonic() < end:
            state = self.api("GET", "/api/state")
            if accept(state):
                return state
            time.sleep(0.02)
        self.fail(f"last state: {state['audio']}")

    def wait_for_audio(self, name):
        return self.wait_for_state(lambda state: state["audio"]["state"] == name)["audio"]

    def wait_for_level(self, low, high):
        return self.events().wait_for(
            "frame", lambda frame: low <= frame["audio"]["level"] <= high)["audio"]

    def test_listens_to_the_chosen_source(self):
        self.assertEqual({"service": "running", "sources": [self.LINE, self.SPEAKERS]}, self.sources())
        self.assertIsNone(self.server.recorded)  # nobody has asked for it
        self.select("line")
        self.assertEqual(self.LINE, self.wait_for_audio("running")["source"])
        audio = self.wait_for_level(0.59, 0.61)
        self.assertEqual((False, 0), (audio["silence"], audio["bpm"]))
        self.events().wait_for(  # a tone of 1000 Hz
            "frame", lambda frame: [frame["audio"][band] for band in ("bass", "mid", "treble")]
            == [0, 1, 0])
        self.select("out.monitor")
        self.wait_for_level(0.99, 1)
        self.select("other", 404)
        self.assertEqual("out.monitor", self.server.recorded)
        self.select(None)
        self.wait_for_audio("simulated")
        self.wait_for_state(lambda _: self.server.recorded is None)

    def test_real_music_controls_the_speed(self):
        self.server.add("player", "Player", 4, 0.5, 150)
        self.wait_for_state(lambda _: len(self.sources()["sources"]) == 3)
        self.select("player")
        events = self.events()
        end = time.monotonic() + 20
        while time.monotonic() < end:
            frame = events.wait_for("frame")
            if frame["audio"]["confidence"] > 0.9 and frame["speed"] > 1.2:
                break
        self.assertAlmostEqual(150, frame["audio"]["bpm"], delta=2)
        self.assertAlmostEqual(150 / 120, frame["speed"], delta=0.06)
        self.assertGreater(frame["audio"]["beats"], 3)
        self.server.remove("player")  # back to the base speed
        events.wait_for("frame", lambda data: data["speed"] == 1)

    def test_source_disappears_and_returns(self):
        self.select("line")
        self.wait_for_level(0.59, 0.61)
        self.server.remove("line")
        self.assertEqual(self.LINE, self.wait_for_audio("missing")["source"])
        self.assertTrue(self.wait_for_level(0, 0)["silence"])
        self.assertEqual([self.SPEAKERS], self.sources()["sources"])
        self.server.add("line", "Line in", None, 0.1)
        self.wait_for_level(0.59, 0.61)
        self.assertEqual("line", self.server.recorded)

    def test_service_restarts(self):
        self.select("line")
        self.wait_for_audio("running")
        self.server.stop()
        self.wait_for_audio("unavailable")
        self.assertEqual({"service": "unavailable", "sources": []}, self.sources())
        self.server.damage = True  # first it only sends nonsense
        self.server.start()
        time.sleep(0.5)
        self.assertEqual("unavailable", self.sources()["service"])
        self.server.damage = False
        self.wait_for_audio("running")
        self.wait_for_level(0.59, 0.61)

    def test_choice_survives_a_restart(self):
        self.select("out.monitor")
        self.wait_for_audio("running")
        self.assertEqual(0, self.program.stop())
        type(self).start_program()
        self.assertEqual(self.SPEAKERS, self.wait_for_audio("running")["source"])


class StorageTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.data = pathlib.Path(directory.name) / "new/data"
        self.program = None
        self.addCleanup(self.stop)

    def start(self):
        self.program = Program(self.data)

    def stop(self, number=signal.SIGTERM):
        if self.program:
            code = self.program.stop(number)
            self.program = None
            return code
        return None

    def api(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.program.port, timeout=TIMEOUT)
        try:
            connection.request(method, path, None if body is None else json.dumps(body),
                               {"Content-Type": "application/json"})
            response = connection.getresponse()
            content = json.loads(response.read())
            self.assertLess(response.status, 300, content)
            return content
        finally:
            connection.close()

    def test_everything_survives_a_restart(self):
        self.start()
        fixture = self.api("GET", "/api/fixtures/1")
        fixture.update(name="Neu", address=200)
        fixture = self.api("POST", "/api/fixtures", fixture)
        scene = self.api("GET", "/api/scenes/8")
        scene["parts"] = ["color", "brightness", "movement"]
        scene["targets"].append(
            {"fixture": fixture["id"], **{k: v for k, v in scene["targets"][0].items() if k != "group"}})
        scene["movements"][0].update(shape="points", points=[[0, 0.25], [1, 0.75]], hold=0.5)
        scene["dimmers"].append({
            "shape": "chase", "low": 0, "high": 1, "hold": 0.5, "fade": 0.25, "pattern": "bounce",
            "width": 1, "cyclesPerSecond": 0.5, "beatsPerCycle": 1,
            "followsTempo": False, "spread": "random"})
        scene["targets"][0].update(dimmer=0, dimmerOffset=0.5)
        scene = self.api("PUT", "/api/scenes/8", scene)
        self.api("DELETE", "/api/scenes/1")
        group = self.api("POST", "/api/groups", {"name": "Köpfe", "fixtures": [fixture["id"], 3]})
        settings = self.api("GET", "/api/settings")
        settings["tempoSpeed"]["smoothingMs"] = 500
        settings = self.api("PUT", "/api/settings", settings)
        self.api("PATCH", "/api/state",
                 {"master": 0.25, "blackout": True, "automatic": True, "held": ["color"]})
        self.api("POST", "/api/layers", {"scene": 8, "group": 2})
        self.api("POST", "/api/layers", {"clear": "brightness", "group": 1})
        layers = self.api("GET", "/api/state")["layers"]
        self.assertEqual([[1, None, 0, None, None], [3, 8, 8, 8, 19]], [layers[0], layers[2]])
        self.assertEqual(0, self.stop())

        self.start()
        self.assertEqual(fixture, self.api("GET", f"/api/fixtures/{fixture['id']}"))
        self.assertEqual(scene, self.api("GET", "/api/scenes/8"))
        self.assertEqual(group, self.api("GET", "/api/groups")[2])
        self.assertEqual(list(range(2, 25)), [entry["id"] for entry in self.api("GET", "/api/scenes")])
        self.assertEqual(settings, self.api("GET", "/api/settings"))
        state = self.api("GET", "/api/state")
        self.assertEqual((layers, 0.25, True), (state["layers"], state["master"], state["blackout"]))
        self.assertEqual((True, ["color"]), (state["automatic"], state["held"]))

    def test_saved_data_survives_a_crash(self):
        """Kills the program while it writes. Answered changes must never be lost."""
        self.start()
        for round_number in range(8):
            scene = self.api("GET", "/api/scenes/1")
            killer = threading.Timer(0.02 + round_number * 0.013, self.program.process.kill)
            killer.start()
            confirmed = scene["revision"]
            try:
                while True:
                    scene["fadeMs"] = scene["revision"] % 60000
                    scene = self.api("PUT", "/api/scenes/1", scene)
                    confirmed = scene["revision"]
            except (OSError, http.client.HTTPException):
                pass
            killer.join()
            self.stop(signal.SIGKILL)
            self.start()
            loaded = self.api("GET", "/api/scenes/1")
            self.assertIn(loaded["revision"], (confirmed, confirmed + 1))
            self.assertEqual([], list(self.data.glob("*.broken")))
            self.assertEqual(24, len(self.api("GET", "/api/scenes")))

    def test_damaged_files_are_kept(self):
        self.start()
        self.stop()
        (self.data / "scene-2.json").write_text('{"name":')
        (self.data / "scene-x.json").write_text("not ours")
        self.start()
        self.assertEqual([1, *range(3, 25)],
                         [entry["id"] for entry in self.api("GET", "/api/scenes")])
        self.assertEqual('{"name":', (self.data / "scene-2.json.broken").read_text())
        self.assertEqual("not ours", (self.data / "scene-x.json").read_text())

    def test_data_of_other_versions_is_not_touched(self):
        self.start()
        self.api("DELETE", "/api/scenes/1")
        self.stop()
        for version, name in ((3, "older"), (18, "newer")):
            with self.subTest(name):
                self.check_is_not_touched(version, name)

    def check_is_not_touched(self, version, name):
        (self.data / "format.json").write_text(json.dumps({"format": version}))
        before = {path.name: path.read_bytes() for path in self.data.iterdir()}
        self.start()
        state = self.api("GET", "/api/state")
        self.assertEqual((name, False), (state["storage"], state["savesShow"]))
        self.api("PATCH", "/api/state", {"master": 0.5})
        self.api("DELETE", "/api/scenes/2")
        self.assertEqual([1, *range(3, 25)],
                         [entry["id"] for entry in self.api("GET", "/api/scenes")])
        self.assertEqual(0, self.stop())
        self.assertEqual(before, {path.name: path.read_bytes() for path in self.data.iterdir()})

    def test_directory_is_locked(self):
        self.start()
        second = subprocess.run([BINARY, "--port", "0", "--data", str(self.data)],
                                capture_output=True, text=True, timeout=TIMEOUT)
        self.assertEqual(1, second.returncode)
        self.assertIn("already used", second.stderr)

    @unittest.skipIf(os.geteuid() == 0, "root ignores permissions")
    def test_failed_writes_are_reported(self):
        self.start()
        self.data.chmod(0o555)
        try:
            with self.assertRaisesRegex(AssertionError, "storage_failed"):
                self.api("POST", "/api/scenes/1/duplicate", {})
            self.assertEqual(24, len(self.api("GET", "/api/scenes")))
        finally:
            self.data.chmod(0o755)


IS_RELEASE = "linux_release" in BINARY


class FirmwareTest(unittest.TestCase):
    """Sends new firmware. Instead of an ESP32, a file receives it."""

    IMAGE = b"\xe9" + bytes(range(256)) * 400
    TYPE = {"Content-Type": "application/octet-stream"}
    request = ServerTest.request
    raw = ServerTest.raw
    read_all = staticmethod(ServerTest.read_all)

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        self.target = self.root / "firmware.bin"
        self.part = self.root / "firmware.bin.part"
        os.environ["UNIGLOW_SIMULATED_FIRMWARE"] = str(self.target)
        self.addCleanup(os.environ.pop, "UNIGLOW_SIMULATED_FIRMWARE")
        self.start()

    def start(self):
        self.program = Program(self.root / "data")
        self.port = self.program.port
        self.addCleanup(self.stop, self.program)

    @staticmethod
    def stop(program):
        if program.process.returncode is None:
            program.stop()
        else:
            program.process.stdout.close()
            program.process.stderr.close()

    def state(self):
        return json.loads(self.request("GET", "/api/state")[1])

    def send(self, image, method="POST", headers=TYPE):
        response, content = self.request(method, "/api/firmware", image, headers)
        return response.status, json.loads(content).get("error", {}).get("code")

    def head(self, size):
        return (f"POST /api/firmware HTTP/1.1\r\nHost: localhost:{self.port}\r\n"
                f"Content-Type: application/octet-stream\r\nContent-Length: {size}\r\n\r\n").encode()

    def wait_for_part(self, exists):
        end = time.monotonic() + TIMEOUT
        while self.part.exists() != exists:
            self.assertLess(time.monotonic(), end)
            time.sleep(0.01)

    @unittest.skipUnless(IS_RELEASE, "only releases must not have the simulation")
    def test_releases_accept_nothing(self):
        self.assertFalse(self.state()["updatable"])
        self.assertEqual(404, self.send(b"\xe9")[0])
        self.assertEqual(413, self.send(self.IMAGE)[0])
        self.assertFalse(self.target.exists() or self.part.exists())

    @unittest.skipIf(IS_RELEASE, "releases have no simulation")
    def test_installs_and_restarts(self):
        self.assertTrue(self.state()["updatable"])
        self.request("PATCH", "/api/state", {"master": 0.5})
        self.assertEqual((200, None), self.send(self.IMAGE))
        self.assertEqual(self.IMAGE, self.target.read_bytes())
        self.assertEqual(0, self.program.process.wait(TIMEOUT))
        self.start()
        self.assertEqual(0.5, self.state()["master"])

    @unittest.skipIf(IS_RELEASE, "releases have no simulation")
    def test_sizes_around_the_input_buffer(self):
        # The first bytes arrive together with the head or on their own.
        for size in (1, 100, 8 * 1024, 8 * 1024 + 1):
            with self.subTest(size=size):
                self.target.unlink(missing_ok=True)
                self.assertIn(b" 200 OK", self.raw(self.head(size) + self.IMAGE[:size]))
                self.assertEqual(self.IMAGE[:size], self.target.read_bytes())
                self.assertEqual(0, self.program.process.wait(TIMEOUT))
                self.start()

    @unittest.skipIf(IS_RELEASE, "releases have no simulation")
    def test_rejects_wrong_files(self):
        for image in (b"x" * 100000, b"\xe9" * (3 * 1024 * 1024 + 1)):
            self.assertEqual((500, "update_failed"), self.send(image))
        self.assertEqual((400, "invalid_value"), self.send(b""))
        self.assertFalse(self.target.exists() or self.part.exists())
        self.assertEqual((200, None), self.send(self.IMAGE))

    @unittest.skipIf(IS_RELEASE, "releases have no simulation")
    def test_rejects_wrong_requests(self):
        self.assertEqual(405, self.send(None, "GET")[0])
        self.assertEqual(415, self.send(b"\xe9", headers={"Content-Type": "text/plain"})[0])
        self.assertEqual(403, self.send(b"\xe9", headers={**self.TYPE, "Origin": "http://example.com"})[0])
        self.assertEqual(403, self.send(b"\xe9", headers={**self.TYPE, "Host": "example.com"})[0])
        self.assertFalse(self.target.exists() or self.part.exists())

    @unittest.skipIf(IS_RELEASE, "releases have no simulation")
    def test_lost_connection_changes_nothing(self):
        with socket.create_connection(("127.0.0.1", self.port), TIMEOUT) as client:
            client.sendall(self.head(len(self.IMAGE)) + self.IMAGE[:50000])
            self.wait_for_part(True)
            # Others can still operate the light, but not install anything.
            self.assertEqual(200, self.request("PATCH", "/api/state", {"master": 0.5})[0].status)
            self.assertEqual((409, "update_running"), self.send(self.IMAGE))
        self.wait_for_part(False)
        self.assertFalse(self.target.exists())
        self.assertEqual((200, None), self.send(self.IMAGE))


class NetworkTest(ServerTest):
    arguments = ("--listen", "0.0.0.0", "--allow-host", "stage.example")

    def test_allows_only_configured_names(self):
        self.assertIn("Warning", self.program.output)
        for host, status in (("192.168.1.5", 200), ("uniglow", 200), ("stage.example", 200),
                             ("localhost", 200), ("evil.example", 403)):
            response, _ = self.request("GET", "/", headers={"Host": f"{host}:{self.port}"})
            self.assertEqual(status, response.status, host)


class EmbeddedFilesTest(ServerTest):
    @classmethod
    def setUpClass(cls):
        cls.directory = tempfile.TemporaryDirectory()
        cls.root = pathlib.Path(cls.directory.name)
        cls.program = Program(cls.root / "data")
        cls.port = cls.program.port

    def test_serves_the_web_folder(self):
        web = ROOT / "web"
        files = [file for file in web.rglob("*") if file.is_file()]
        self.assertGreater(len(files), 10)
        for file in files:
            response, content = self.request("GET", "/" + file.relative_to(web).as_posix())
            self.assertEqual(200, response.status, file)
            self.assertEqual("gzip", response.getheader("Content-Encoding"))
            self.assertEqual(strip_comments(file.read_bytes(), file.suffix), gzip.decompress(content), file)
        for path in ("/js/ai-setup.js", "/js/lights.js"):  # from other folders
            response, content = self.request("GET", path)
            self.assertEqual(200, response.status, path)
            self.assertTrue(gzip.decompress(content).startswith(b"export default "), path)
        response, content = self.request("GET", "/")
        self.assertEqual("text/html; charset=utf-8", response.getheader("Content-Type"))
        self.assertEqual((web / "index.html").read_bytes(), gzip.decompress(content))

    def test_nothing_else_is_reachable(self):
        for path in ("/missing.js", "/js", "/../README.md", "/index.htm", "//index.html"):
            self.assertEqual(404, self.request("GET", path)[0].status, path)

    def test_no_external_resources(self):
        for file in (ROOT / "web").rglob("*.*"):
            for url in re.findall(r"(?:https?:)?//[a-z0-9.-]+\.[a-z]{2,}", file.read_text()):
                self.assertEqual("http://www.w3.org", url, file)


class CommandLineTest(unittest.TestCase):
    def run_program(self, *arguments):
        return subprocess.run([BINARY, *arguments], capture_output=True, text=True, timeout=TIMEOUT)

    def test_invalid_options(self):
        for arguments in (["--dmx"], ["--dmx", "x"], ["--port"], ["--port", "x"], ["--port", "65536"], ["--port", "-1"],
                          ["--listen", "example"], ["--listen", "::"], ["--allow-host", "a:1"],
                          ["--web", ""], ["--data", ""], ["--config"], ["--config", ""], ["--other"], ["extra"]):
            result = self.run_program(*arguments)
            self.assertEqual(2, result.returncode, arguments)
            self.assertIn("Usage:", result.stderr)

    def test_problems_at_the_start(self):
        result = self.run_program("--web", "/does/not/exist")
        self.assertEqual(1, result.returncode)
        result = self.run_program("--data", "/dev/null/data")
        self.assertEqual(1, result.returncode)
        self.assertIn("data directory", result.stderr)
        with socket.create_server(("127.0.0.1", 0)) as other:
            with tempfile.TemporaryDirectory() as data:
                result = self.run_program("--data", data, "--port", str(other.getsockname()[1]))
        self.assertEqual(1, result.returncode)
        self.assertIn("cannot listen", result.stderr)

    def test_help_and_demo(self):
        self.assertIn("--port", self.run_program("--help").stdout)
        self.assertIn("41 frames", self.run_program("--demo", "--fast", "--seconds", "1").stdout)


class ConfigFileTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = pathlib.Path(directory.name)
        self.file = self.root / "uniglow" / "uniglow.conf"
        self.file.parent.mkdir()
        self.system_file = self.root / "system.conf"

    def run_program(self, *arguments):
        return subprocess.run([BINARY, *arguments], capture_output=True, text=True, timeout=TIMEOUT,
                              env={**os.environ, "XDG_CONFIG_HOME": str(self.root),
                                   "UNIGLOW_SYSTEM_CONFIG": str(self.system_file)})

    def start(self, *arguments):
        # Program() sets the port, the data and the DMX output on the command line.
        program = Program(self.root / "data", *arguments)
        self.addCleanup(program.stop)
        return program

    def host_status(self, program, host):
        connection = http.client.HTTPConnection("127.0.0.1", program.port, timeout=TIMEOUT)
        try:
            connection.request("GET", "/api/state", headers={"Host": f"{host}:{program.port}"})
            return connection.getresponse().status
        finally:
            connection.close()

    def test_settings_and_precedence(self):
        self.file.write_bytes(b"# A comment\r\n\r\n  allow-host=one.example \r\n"
                              b"allow-host = two.example\n\tport\t=\t1\ndmx = udmx\n"
                              b"data = /dev/null/data")
        program = self.start("--config", str(self.file))
        self.assertIn(f"Configuration: {self.file}", program.output)
        self.assertIn("DMX output: simulated", program.output)
        for host, status in (("one.example", 200), ("two.example", 200), ("three.example", 403)):
            self.assertEqual(status, self.host_status(program, host), host)

    def test_host_names_on_the_command_line_replace_those_of_the_file(self):
        self.file.write_text("allow-host = one.example\nallow-host = two.example\n")
        program = self.start("--config", str(self.file), "--allow-host", "three.example",
                             "--allow-host", "four.example")
        for host, status in (("one.example", 403), ("two.example", 403),
                             ("three.example", 200), ("four.example", 200)):
            self.assertEqual(status, self.host_status(program, host), host)

    def test_default_file(self):
        self.file.write_text("data = /dev/null/data\n")
        result = self.run_program("--dmx", "simulated", "--port", "0")
        self.assertEqual(1, result.returncode)
        self.assertIn("/dev/null/data", result.stderr)

    def test_file_of_the_computer(self):
        self.system_file.write_text("data = /dev/null/system\n")
        result = self.run_program("--dmx", "simulated", "--port", "0")
        self.assertEqual(1, result.returncode)
        self.assertIn("/dev/null/system", result.stderr)

        self.system_file.write_text("broken\n")
        result = self.run_program()
        self.assertEqual(1, result.returncode)
        self.assertIn(f"{self.system_file}, line 1: ", result.stderr)

    def test_file_of_the_user_replaces_the_one_of_the_computer(self):
        # Not even read, so its mistakes do not matter.
        self.system_file.write_text("broken\n")
        self.file.write_text("data = /dev/null/user\n")
        result = self.run_program("--dmx", "simulated", "--port", "0")
        self.assertEqual(1, result.returncode)
        self.assertIn("/dev/null/user", result.stderr)

        # A mistake is reported instead of silently using the other file.
        self.system_file.write_text("data = /dev/null/system\n")
        self.file.write_text("broken\n")
        self.assertIn(f"{self.file}, line 1: ", self.run_program().stderr)

    def test_chosen_file_replaces_the_others(self):
        self.file.write_text("broken\n")
        self.system_file.write_text("broken\n")
        chosen = self.root / "chosen.conf"
        chosen.write_text("data = /dev/null/chosen\n")
        result = self.run_program("--config", str(chosen), "--dmx", "simulated", "--port", "0")
        self.assertIn("/dev/null/chosen", result.stderr)
        # A missing one is a mistake, even if there are others.
        result = self.run_program("--config", str(self.root / "missing"))
        self.assertEqual(1, result.returncode)
        self.assertIn("cannot open", result.stderr)

    def test_missing_file(self):
        self.assertNotIn("Configuration:", self.start().output)
        result = self.run_program("--config", str(self.root / "missing"))
        self.assertEqual(1, result.returncode)
        self.assertIn("cannot open", result.stderr)

    def test_invalid_files(self):
        for line in (b"port", b"= 1", b"port =", b"port = 65536", b"port = 80 # web", b"Port = 80",
                     b"other = 1", b"--port = 80", b"seconds = 1", b"config = /a", b"listen = ::",
                     b"dmx = x", b"allow-host = a:1", b"data = ~/show", b"data =", b"web = web",
                     b"data = /tmp\0x", b"\xff\xfe"):
            self.file.write_bytes(b"# first\n" + line + b"\n")
            result = self.run_program()
            self.assertEqual(1, result.returncode, line)
            self.assertIn(f"{self.file}, line 2: ", result.stderr)

    def test_unreadable_files(self):
        self.file.write_bytes(b"#" * (64 * 1024 + 1))
        for path in (self.file, self.root, "/dev/zero"):
            result = self.run_program("--config", str(path))
            self.assertEqual(1, result.returncode, path)
            self.assertIn(str(path), result.stderr)

    def test_help_and_demo_ignore_the_file(self):
        self.file.write_text("broken")
        self.assertEqual(0, self.run_program("--help").returncode)
        self.assertEqual(0, self.run_program("--demo", "--fast", "--seconds", "1").returncode)


if __name__ == "__main__":
    unittest.main(verbosity=2)

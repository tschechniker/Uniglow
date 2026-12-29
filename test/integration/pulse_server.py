# SPDX-License-Identifier: GPL-3.0-or-later
"""A tiny audio service that speaks the part of PulseAudio Uniglow needs."""

import math
import pathlib
import socket
import struct
import threading
import time

NONE = 0xFFFFFFFF
RATE = 48000


def number(value):
    return b"L" + struct.pack(">I", value)


def text(value):
    return b"t" + value.encode() + b"\0"


FORMAT = b"a\x03\x01" + struct.pack(">I", RATE) + b"m\x01\x00"
TIME = b"U" + bytes(8)


class PulseServer:
    """Offers sources. Each one plays a sine with its own amplitude."""

    def __init__(self, path):
        self.path = pathlib.Path(path)
        # id: (name, index of the monitored output, amplitude from 0 to 1 and,
        # for a tone that is only audible on beats, the tempo)
        self.sources = {}
        self.recorded = None  # the source that somebody listens to
        self.damage = False  # answers with a truncated list
        self.listener = None
        self.client = None
        self.lock = threading.RLock()

    def start(self):
        self.listener = socket.socket(socket.AF_UNIX)
        self.listener.bind(str(self.path))
        self.listener.listen()
        for target in (self.accept, self.play):
            threading.Thread(target=target, args=(self.listener,), daemon=True).start()

    def stop(self):
        listener, self.listener = self.listener, None
        listener.shutdown(socket.SHUT_RDWR)
        listener.close()
        self.path.unlink()
        with self.lock:
            self.recorded = None
            if self.client:
                self.client.shutdown(socket.SHUT_RDWR)

    def add(self, name, *properties):
        with self.lock:
            self.sources[name] = properties
            self.command(66, NONE, number(0x01) + number(1))

    def remove(self, name):
        with self.lock:
            del self.sources[name]
            if self.recorded == name:
                self.recorded = None
                self.command(65, NONE, number(0))
            self.command(66, NONE, number(0x21) + number(1))

    def send(self, channel, content):
        with self.lock:
            if not self.client:
                return
            try:
                self.client.sendall(struct.pack(">IIIII", len(content), channel, 0, 0, 0) + content)
            except OSError:
                pass

    def command(self, command, tag, content=b""):
        self.send(NONE, number(command) + number(tag) + content)

    def accept(self, listener):
        while True:
            try:
                client, _ = listener.accept()
            except OSError:
                return
            with self.lock:
                self.client = client
            with client, client.makefile("rb") as stream:
                try:
                    while header := stream.read(20):
                        self.answer(stream.read(struct.unpack(">I", header[:4])[0]))
                except OSError:
                    pass
            with self.lock:
                self.client = self.recorded = None

    def answer(self, content):
        command, tag = (struct.unpack(">I", content[i:i + 4])[0] for i in (1, 6))
        with self.lock:
            if command == 8:
                self.command(2, tag, number(35))
            elif command == 24:
                sources = b"".join(self.describe(*item) for item in self.sources.items())
                self.command(2, tag, sources[:-3] if self.damage else sources)
            elif command == 5:
                # Behind the format of the stream and the index.
                start = 10 + len(FORMAT) + 5 + 1
                name = content[start:content.index(b"\0", start)].decode()
                if name not in self.sources:
                    self.command(0, tag, number(5))
                    return
                self.command(2, tag, number(0) + number(1) + number(4096) + number(960) + FORMAT
                             + number(1) + text(name) + b"0" + TIME)
                self.recorded = name
            else:
                if command == 6:
                    self.recorded = None
                self.command(2, tag)

    @staticmethod
    def describe(name, properties):
        label, monitor, *_ = properties
        return (number(1) + text(name) + text(label) + FORMAT + number(NONE)
                + b"v\x01" + bytes(4) + b"0" + number(NONE if monitor is None else monitor)
                + (b"N" if monitor is None else text("output")) + TIME + text("test") + number(0)
                + b"P" + text("a") + number(2) + b"x" + struct.pack(">I", 2) + b"b\0" + b"N" + TIME)

    def play(self, listener):
        position = 0
        while self.listener is listener:
            with self.lock:
                if self.recorded:
                    _, _, amplitude, *tempo = self.sources[self.recorded]
                    beat = RATE * 60 // tempo[0] if tempo else 1
                    samples = [int(32767 * amplitude * math.sin(math.tau * 1000 * i / RATE))
                               if i % beat < RATE // 50 else 0
                               for i in range(position, position + RATE // 50)]
                    # An odd split, because the protocol does not promise whole samples.
                    data = struct.pack(f"<{len(samples)}h", *samples)
                    self.send(0, data[:333])
                    self.send(0, data[333:])
                    position += len(samples)
            time.sleep(0.02)

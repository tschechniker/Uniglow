#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Creates the wiring diagrams and tables in docs/hardware from wiring.json.

Usage: wiring_diagrams.py [output directory]

Uses only the Python standard library. The result is always the same for the
same input, so that test/hardware/run.py can compare it with the committed files.
"""

import html
import json
import pathlib
import sys

DOCS = pathlib.Path(__file__).resolve().parents[1] / "docs/hardware"
WIDTH, HEIGHT = 1910, 1420
BUS_Y = {"+5V": 1010, "GND": 1060}
BUS_X = (40, 1870)
PITCH = 34
LANE = 27
COLORS = {"red": "#c81e1e", "black": "#1f2328", "orange": "#c2570c", "yellow": "#8a6d00",
          "green": "#15803d", "blue": "#1d4ed8", "purple": "#7e22ce", "brown": "#7c4a21",
          "grey": "#64748b", "white": "#94a3b8"}
# Vertical lanes between the components, left to right.
GAPS = {"outer_left": (60, 5), "left": (440, 11), "right": (1060, 4), "max485": (1265, 3),
        "outer_right": (1567, 5)}
NAMES = {"inlet": "5 V inlet", "fuse": "F1", "bus": "Distributor", "max485": "MAX485", "cap": "C1",
         "r1": "R1", "r2": "R2", "di": "R1, side of the module", "xlr": "XLR", "pcm1808": "PCM1808",
         "jack": "Line input", "plug": "Internal USB-C plug"}


class Pin:
    def __init__(self, x, y, side, label, gpio=None):
        self.x, self.y, self.side, self.label, self.gpio = x, y, side, label, gpio


def parse_pin(text):
    """"D10=21" is a pin D10 with GPIO21, "21" is a pin 21 with GPIO21."""
    label, _, gpio = text.partition("=")
    if not gpio and label.isdigit():
        gpio = label
    return label, int(gpio) if gpio else None


class Component:
    def __init__(self, x, y, width, height, title):
        self.x, self.y, self.width, self.height, self.title = x, y, width, height, title
        self.pins = {}

    def add(self, key, side, offset, label=None, gpio=None):
        x, y = {"left": (self.x, self.y + offset), "right": (self.x + self.width, self.y + offset),
                "up": (self.x + offset, self.y), "down": (self.x + offset, self.y + self.height)}[side]
        self.pins[key] = Pin(x, y, side, label or key, gpio)


def components(board):
    parts = {}
    rows = max(len(board["left"]), len(board["right"]))
    esp = parts["board"] = Component(745, 190, 290, rows * PITCH + 50, board["name"])
    for side, letter in (("left", "L"), ("right", "R")):
        for index, text in enumerate(board[side]):
            label, gpio = parse_pin(text)
            esp.add(f"{letter}{index + 1}", side, 25 + index * PITCH, label, gpio)

    jack = parts["jack"] = Component(200, 95, 230, 75, "LINE IN, 3.5 mm")
    pcm = parts["pcm1808"] = Component(200, 330, 230, 300, "PCM1808 module")
    for index, (contact, pin) in enumerate((("Tip", "LIN"), ("Ring", "RIN"), ("Sleeve", "AGND"))):
        jack.add(contact, "down", 40 + index * 75)
        pcm.add(pin, "up", 40 + index * 75, "GND" if pin == "AGND" else pin)
    for index, pin in enumerate(("3.3V", "GND", "SCK", "LRC", "OUT", "BCK")):
        pcm.add(pin, "right", 62 + index * PITCH)
    for index, pin in enumerate(("+5V", "MD0", "MD1", "FMT")):
        pcm.add(pin, "left", 62 + index * PITCH)

    max485 = parts["max485"] = Component(1370, 330, 170, 190, "MAX485 module")
    for index, pin in enumerate(("DI", "DE", "RE", "RO")):
        max485.add(pin, "left", 62 + index * PITCH)
    for index, pin in enumerate(("VCC", "B", "A", "GND")):
        max485.add(pin, "right", 62 + index * PITCH)
    xlr = parts["xlr"] = Component(1720, 640, 150, 165, "DMX, XLR")
    for index, pin in enumerate(("1", "2", "3")):
        xlr.add(pin, "left", 62 + index * PITCH)

    y = max485.pins["DI"].y
    r1 = parts["r1"] = Component(1180, y - 16, 44, 32, "")
    r1.add("1", "left", 16)
    r1.add("2", "right", 16)
    junction = parts["di"] = Component(1238, y, 0, 0, "")
    junction.add("DI", "down", 0)
    r2 = parts["r2"] = Component(1216, 640, 44, 90, "")
    r2.add("1", "up", 22)
    r2.add("2", "down", 22)

    inlet = parts["inlet"] = Component(790, 1335, 200, 60, "5V inlet, USB-C")
    inlet.add("+5V", "up", 45)
    inlet.add("GND", "up", 155)
    fuse = parts["fuse"] = Component(813, 1190, 44, 36, "")
    fuse.add("1", "down", 22)
    fuse.add("2", "up", 22)
    cap = parts["cap"] = Component(1330, 1190, 200, 60, "C1  220 µF / 10 V")
    cap.add("+", "up", 45)
    cap.add("-", "up", 155)
    if any(role.startswith("plug.") for role in board["roles"].values()):
        plug = parts["plug"] = Component(790, 775, 200, 75, "USB-C plug")
        plug.add("VBUS", "down", 45)
        plug.add("GND", "down", 155)
    return parts


def resolve_wires(data, board):
    """Replaces @roles by the pins of the board."""
    wires = []
    for wire in data["wires"] + board.get("extra_wires", []):
        wire = dict(wire)
        for end in ("from", "to"):
            if wire[end].startswith("@"):
                wire[end] = board["roles"][wire[end][1:]]
        if wire["note"].startswith("@"):
            wire["note"] = board[wire["note"][1:]]
        wires.append(wire)
    return wires


def gap_of(name, pin):
    if name == "board":
        return pin.side
    return {("pcm1808", "right"): "left", ("pcm1808", "left"): "outer_left",
            ("max485", "left"): "max485", ("max485", "right"): "outer_right",
            ("r1", "left"): "right", ("xlr", "left"): "outer_right"}[(name, pin.side)]


def plan_routes(parts, wires):
    """Lists for each wire its ends and the gaps in which it needs a lane."""
    routes = []
    over = 0
    for wire in wires:
        ends = [wire["from"].split(".", 1), wire["to"].split(".", 1)]
        if ends[0][0] == "bus":
            ends.reverse()
        (name_a, key_a), (name_b, key_b) = ends
        a = parts[name_a].pins[key_a]
        route = {"wire": wire, "a": a, "bus": None, "b": None, "gaps": [], "over": None}
        if name_b == "bus":
            route["bus"] = key_b
            if a.side in ("left", "right"):
                route["gaps"] = [gap_of(name_a, a)]
        else:
            b = route["b"] = parts[name_b].pins[key_b]
            if a.x != b.x and a.y != b.y:
                gaps = [gap_of(name_a, a), gap_of(name_b, b)]
                if gaps[0] == gaps[1]:
                    gaps.pop()
                else:
                    route["over"] = 135 - over * LANE
                    over += 1
                route["gaps"] = gaps
        routes.append(route)
    return routes


def path_of(route, lanes):
    a, b = route["a"], route["b"]
    if route["bus"]:
        x = lanes[0] if lanes else a.x
        points = [(a.x, a.y), (x, a.y), (x, BUS_Y[route["bus"]])]
    elif not lanes:
        points = [(a.x, a.y), (b.x, b.y)]
    elif len(lanes) == 1:
        points = [(a.x, a.y), (lanes[0], a.y), (lanes[0], b.y), (b.x, b.y)]
    else:
        points = [(a.x, a.y), (lanes[0], a.y), (lanes[0], route["over"]),
                  (lanes[1], route["over"]), (lanes[1], b.y), (b.x, b.y)]
    return [point for index, point in enumerate(points) if index == 0 or point != points[index - 1]]


def segments(path):
    return list(zip(path, path[1:]))


def crosses(first, second):
    """True if a horizontal and a vertical segment cross or touch."""
    if (first[0][1] == first[1][1]) == (second[0][1] == second[1][1]):
        return False
    if first[0][1] != first[1][1]:
        first, second = second, first
    (x1, y), (x2, _) = first
    (x, y1), (_, y2) = second
    return min(x1, x2) <= x <= max(x1, x2) and min(y1, y2) <= y <= max(y1, y2)


def crossings(paths):
    count = 0
    for index, path in enumerate(paths):
        for other in paths[index + 1:]:
            count += sum(crosses(s, t) for s in segments(path) for t in segments(other))
    return count


def assign_lanes(routes):
    """Gives each wire its own lane and swaps lanes while this saves crossings."""
    slots = {gap: [start + LANE * i for i in range(count)] for gap, (start, count) in GAPS.items()}
    users = {gap: [] for gap in GAPS}
    for index, route in enumerate(routes):
        for position, gap in enumerate(route["gaps"]):
            users[gap].append((index, position))
    for gap, entries in users.items():
        if len(entries) > len(slots[gap]):
            raise SystemExit(f"not enough lanes in the gap {gap}: {len(entries)}")
        entries += [None] * (len(slots[gap]) - len(entries))

    def paths():
        lanes = [[0] * len(route["gaps"]) for route in routes]
        for gap, entries in users.items():
            for x, entry in zip(slots[gap], entries):
                if entry:
                    lanes[entry[0]][entry[1]] = x
        return [path_of(route, lane) for route, lane in zip(routes, lanes)]

    best = crossings(paths())
    improved = True
    while improved:
        improved = False
        for entries in users.values():
            for i in range(len(entries)):
                for j in range(i + 1, len(entries)):
                    entries[i], entries[j] = entries[j], entries[i]
                    count = crossings(paths())
                    if count < best:
                        best, improved = count, True
                    else:
                        entries[i], entries[j] = entries[j], entries[i]
    return paths()


def overlap(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


def place_labels(paths, wires, parts):
    """Finds a place on each wire where the label covers nothing else."""
    blocked = [(p.x - 8, p.y - 8, p.x + p.width + 8, p.y + p.height + 8) for p in parts.values()]
    blocked += [(BUS_X[0], y - 12, BUS_X[1], y + 12) for y in BUS_Y.values()]
    labels = []
    order = sorted(range(len(paths)), key=lambda i: sum(
        abs(a[0] - b[0]) + abs(a[1] - b[1]) for a, b in segments(paths[i])))
    for index in order:
        text = f'{wires[index]["id"]} {wires[index]["signal"]}'
        length = len(text) * 9.6 + 14
        found = None
        for wanted in (length, 0):
            candidates = sorted(segments(paths[index]), key=lambda s: -abs(s[0][0] - s[1][0]) - abs(s[0][1] - s[1][1]))
            for (x1, y1), (x2, y2) in candidates:
                vertical = x1 == x2
                size = abs(y1 - y2) + abs(x1 - x2)
                if size < wanted + 8:
                    continue
                for step in range(0, int(size / 2), 6):
                    for sign in (1, -1):
                        x = (x1 + x2) / 2 + (0 if vertical else sign * step)
                        y = (y1 + y2) / 2 + (sign * step if vertical else 0)
                        w, h = (22, length) if vertical else (length, 22)
                        box = (x - w / 2, y - h / 2, x + w / 2, y + h / 2)
                        if any(overlap(box, other) for other in blocked):
                            continue
                        others = [s for i, path in enumerate(paths) if i != index for s in segments(path)]
                        if any(overlap(box, (min(a[0], b[0]) - 6, min(a[1], b[1]) - 6,
                                             max(a[0], b[0]) + 6, max(a[1], b[1]) + 6)) for a, b in others):
                            continue
                        found = (x, y, w, h, vertical, text, box)
                        break
                    if found:
                        break
                if found:
                    break
            if found:
                break
        if not found:
            raise SystemExit(f"no space for the label {text}")
        blocked.append(found[6])
        labels.append((index, found))
    return labels


def text_at(x, y, text, size=17, anchor="middle", weight=400, fill="#1f2328", extra=""):
    return (f'<text x="{x:g}" y="{y:g}" font-size="{size}" text-anchor="{anchor}" '
            f'font-weight="{weight}" fill="{fill}"{extra}>{html.escape(text)}</text>')


def draw_component(name, part, used, board):
    fill = {"board": "#dbeafe", "r1": "#fef3c7", "r2": "#fef3c7", "fuse": "#fef3c7"}.get(name, "#f1f5f9")
    out = [f'<rect x="{part.x}" y="{part.y}" width="{part.width}" height="{part.height}" rx="6" '
           f'fill="{fill}" stroke="#475569" stroke-width="2"/>']
    middle = part.x + part.width / 2
    if name == "board":
        out.append(f'<rect x="{middle - 65}" y="{part.y - 32}" width="130" height="32" fill="#475569"/>')
        out.append(text_at(middle, part.y - 10, "ANTENNA", 16, weight=700, fill="#ffffff"))
        center = part.y + part.height / 2 + 90
        for offset, line, weight in ((-36, board["name"].split(" N16")[0].replace("Arduino ", ""), 700),
                                     (-12, "component side", 400), (12, "buttons:", 400),
                                     (32, board["buttons"], 400)):
            out.append(text_at(middle, center + offset, line, 14, weight=weight))
        out.append(text_at(middle, part.y + part.height - 8, board["usb"], 15, weight=700))
    elif name in ("r1", "r2", "fuse"):
        lines = {"r1": ("R1", "1 kΩ"), "r2": ("R2", "20 kΩ*"), "fuse": ("F1", "1.1 A")}[name]
        out.append(text_at(middle, part.y + part.height / 2 + 6, lines[0], 16, weight=700))
        x, y, anchor = {"r1": (middle, part.y - 8, "middle"),
                        "r2": (part.x - 6, part.y + part.height / 2 + 6, "end"),
                        "fuse": (part.x - 6, part.y + 24, "end")}[name]
        out.append(text_at(x, y, lines[1], 16, anchor))
    else:
        y = {"jack": 32, "pcm1808": 264, "xlr": 28, "max485": 28, "inlet": 50, "cap": 50, "plug": 28}[name]
        out.append(text_at(middle, part.y + y, part.title, 17, weight=700))
        if name == "pcm1808":
            out.append(text_at(middle, part.y + 286, "optional, prepared", 15))
    for key, pin in part.pins.items():
        active = f"{name}.{key}" in used
        color = "#1f2328" if active else "#64748b"
        weight = 700 if active else 400
        if name not in ("r1", "r2", "fuse"):
            gpio = f" · GPIO{pin.gpio}" if name == "board" and pin.gpio is not None and active else ""
            label = pin.label
            if name == "xlr":
                label += {"1": " GND", "2": " data -", "3": " data +"}[key]
            if pin.side == "left":
                out.append(text_at(pin.x + 12, pin.y + 6, label + gpio, 16, "start", weight, color))
            elif pin.side == "right":
                out.append(text_at(pin.x - 12, pin.y + 6, label + gpio, 16, "end", weight, color))
            else:
                out.append(text_at(pin.x, pin.y + (22 if pin.side == "up" else -10), label, 16, "middle", weight, color))
        out.append(f'<circle cx="{pin.x}" cy="{pin.y}" r="5" fill="{"#1f2328" if active else "#ffffff"}" '
                   f'stroke="#475569" stroke-width="1.5"/>')
        if name == "max485" and key == "RO":
            out.append(f'<path d="M{pin.x - 24} {pin.y - 8}l16 16m0 -16l-16 16" stroke="#c81e1e" stroke-width="3"/>')
            out.append(text_at(middle, part.y + part.height + 22, "Never connect RO", 16, "middle", 700, "#c81e1e"))
    return out


def create_svg(data, board_id):
    board = data["boards"][board_id]
    parts = components(board)
    wires = resolve_wires(data, board)
    routes = plan_routes(parts, wires)
    paths = assign_lanes(routes)
    used = {wire[end] for wire in wires for end in ("from", "to")}
    title = f'Uniglow wiring: {board["name"]}'
    out = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {WIDTH} {HEIGHT}" role="img" '
           'aria-labelledby="title" font-family="system-ui, sans-serif">',
           "<!-- Created by scripts/wiring_diagrams.py, do not edit. -->",
           f'<title id="title">{html.escape(title)}</title>',
           # Its own background keeps the diagram readable on dark pages.
           f'<rect width="{WIDTH}" height="{HEIGHT}" rx="12" fill="#ffffff"/>',
           text_at(WIDTH - 40, 40, title, 24, "end", 700),
           text_at(WIDTH - 40, 66, "Board from above, antenna up. Lines are connected only at dots.", 16, "end")]
    for name, y in BUS_Y.items():
        color = COLORS["red" if name == "+5V" else "black"]
        out.append(f'<path d="M{BUS_X[0]} {y}H{BUS_X[1]}" stroke="{color}" stroke-width="12" stroke-linecap="round"/>')
    out.append(text_at(BUS_X[1], BUS_Y["+5V"] - 14, "+5V distributor", 17, "end", 700, COLORS["red"]))
    out.append(text_at(BUS_X[1], BUS_Y["GND"] + 28, "GND distributor", 17, "end", 700))
    for wire, path in zip(wires, paths):
        points = " ".join(f"{x:g},{y:g}" for x, y in path)
        dash = ' stroke-dasharray="9 4"' if wire["color"] == "white" else ""
        out.append(f'<polyline points="{points}" fill="none" stroke="#ffffff" stroke-width="9"/>')
        out.append(f'<polyline id="{wire["id"]}" data-from="{wire["from"]}" data-to="{wire["to"]}" points="{points}" '
                   f'fill="none" stroke="{COLORS[wire["color"]]}" stroke-width="3.5"{dash}/>')
    for name, part in parts.items():
        if name != "di":
            out += draw_component(name, part, used, board)
    for route, path in zip(routes, paths):
        if route["bus"]:
            out.append(f'<circle cx="{path[-1][0]}" cy="{path[-1][1]}" r="8" fill="#ffffff" stroke="#1f2328" stroke-width="3"/>')
    junction = parts["di"]
    out.append(f'<circle cx="{junction.x}" cy="{junction.y}" r="6" fill="{COLORS["yellow"]}"/>')
    split = paths[[wire["id"] for wire in wires].index("D7")][1]
    other = paths[[wire["id"] for wire in wires].index("P7")][1]
    near = min(split, other)
    out.append(f'<circle cx="{near[0]}" cy="{near[1]}" r="6" fill="{COLORS["black"]}"/>')
    for index, (x, y, w, h, vertical, text, _) in place_labels(paths, wires, parts):
        color = COLORS[wires[index]["color"]] if wires[index]["color"] != "white" else "#475569"
        out.append(f'<rect x="{x - w / 2:g}" y="{y - h / 2:g}" width="{w:g}" height="{h:g}" rx="5" fill="#ffffff" '
                   f'stroke="{color}" stroke-width="1.5"/>')
        turn = f' transform="rotate(-90 {x:g} {y:g})"' if vertical else ""
        out.append(text_at(x, y + 5, text, 15, weight=700, fill=color, extra=turn))
    out.append(text_at(1870, 1320, "* R2 depends on a measurement, see the build guide.", 16, "end"))
    out.append(text_at(1870, 1346, "The GND pin next to LIN and RIN must be found with a multimeter.", 16, "end"))
    out.append(text_at(1870, 1372, "Signal names are as seen from the ESP32. Colors are a suggestion.", 16, "end"))
    out.append("</svg>")
    return "\n".join(out) + "\n"


def describe(end, parts, board):
    name, key = end.split(".", 1)
    if name == "di":
        return NAMES[name]
    if name in ("r1", "r2", "fuse"):
        return NAMES[name]
    if name == "bus":
        return f"{key} distributor"
    pin = parts[name].pins[key]
    if name != "board":
        extra = " next to the inputs" if key == "AGND" else ""
        return f"{NAMES[name]} `{pin.label}`{extra}"
    side = "left" if pin.side == "left" else "right"
    gpio = f" (GPIO{pin.gpio})" if pin.gpio is not None else ""
    return f"Board `{pin.label}`{gpio}, {side} pin {key[1:]}"


def create_page(data, board_id):
    board = data["boards"][board_id]
    parts = components(board)
    out = ["<!-- Created by scripts/wiring_diagrams.py from wiring.json, do not edit. -->", "",
           f'# Wiring: {board["name"]}', "",
           "Part of the [build guide](README.md). Follow its steps, some measurements come before the wiring.", "",
           f"[![Wiring diagram]({f'wiring-{board_id}.svg'})]({f'wiring-{board_id}.svg'})", "",
           "The board is shown from its component side, with the antenna at the top and the USB port at the bottom. "
           "The pin numbers in the table count from the top. Open the image to enlarge it.", "", "## This board", ""]
    out += [f"- {note}" for note in board["notes"]]
    groups = (("Power", "P", ""), ("DMX", "D", "**Never connect `RO`.** It carries 5 V and can damage the ESP32."),
              ("Audio (optional)", "A", "The firmware does not use the line input yet. You can leave out this part."))
    wires = resolve_wires(data, board)
    for title, letter, intro in groups:
        out += ["", f"## {title}", ""]
        if intro:
            out += [intro, ""]
        out += ["| Wire | From | To | Signal | Color | Note |", "|---|---|---|---|---|---|"]
        for wire in wires:
            if wire["id"].startswith(letter):
                out.append(f'| {wire["id"]} | {describe(wire["from"], parts, board)} | {describe(wire["to"], parts, board)} '
                           f'| {wire["signal"]} | {wire["color"]} | {wire["note"]} |')
    return "\n".join(out) + "\n"


def main():
    output = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else DOCS
    data = json.loads((DOCS / "wiring.json").read_text(encoding="utf-8"))
    for board_id in data["boards"]:
        (output / f"wiring-{board_id}.svg").write_text(create_svg(data, board_id), encoding="utf-8")
        (output / f"wiring-{board_id}.md").write_text(create_page(data, board_id), encoding="utf-8")


if __name__ == "__main__":
    main()

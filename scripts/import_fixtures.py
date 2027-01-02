#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Creates the fixture library of Uniglow from the fixture definitions of QLC+.

Usage: scripts/import_fixtures.py QLC_DIRECTORY [--report]

QLC_DIRECTORY is a Git checkout of QLC+ at the commit below. Writes the files in
library/, whose README describes the format. Only takes over modes that Uniglow
supports completely, and leaves out everything that is not clear. With --report,
also lists what was left out and why. Uses only the Python standard library.
"""

import collections
import json
import pathlib
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ElementTree

ROOT = pathlib.Path(__file__).resolve().parents[1]
LIBRARY = ROOT / "library"
SOURCE = "https://github.com/mcallegari/qlcplus"
COMMIT = "3fef05006d49d95fc99f4ee79105a493536500ed"
NAMESPACE = "{http://www.qlcplus.org/FixtureDefinition}"

# The limits of Uniglow, see lib/core/include/uniglow/fixtures.h.
MAX_CHANNELS = 512
MAX_FUNCTIONS = 128
MAX_FIXED = 64
MAX_SECTIONS = 16
MAX_GOBOS = 16
MAX_GOBO_BYTES = 24
ANGLES = range(10, 1081)

COLORS = {"Red": "red", "Green": "green", "Blue": "blue", "White": "white", "Amber": "amber", "UV": "uv",
          "Cyan": "cyan", "Magenta": "magenta", "Yellow": "yellow"}
FILTERS = {"cyan", "magenta", "yellow"}
LIGHTS = {"dimmer", *COLORS.values()}
SHAREABLE = {"dimmer", "shutter"}  # can act on all sections
WITH_FINE = LIGHTS | {"pan", "tilt", "zoom", "focus"}

# What a channel does according to its preset, and the DMX values if they are not the usual ones.
PRESETS = {
    "IntensityMasterDimmer": "dimmer", "IntensityDimmer": "dimmer",
    **{f"Intensity{name}": function for name, function in COLORS.items()},
    "PositionPan": "pan", "PositionTilt": "tilt", "ColorWheel": "colorWheel",
    "BeamZoomSmallBig": "zoom", "BeamZoomBigSmall": ("zoom", {"low": 255, "high": 0, "rest": 0.5}),
    "BeamFocusNearFar": "focus", "BeamFocusFarNear": ("focus", {"low": 255, "high": 0, "rest": 0.5}),
    "ShutterIrisMaxToMin": "iris", "ShutterIrisMinToMax": ("iris", {"low": 0, "high": 255}),
    "ColorCTOMixer": "colorTemperature",
    "PrismRotationSlowFast": "prismRotation",
}
PRESETS |= {f"{name}Fine": f"{function}.fine" for name, function in PRESETS.items()
            if isinstance(function, str) and function in WITH_FINE}
PRESETS |= {"BeamZoomFine": "zoom.fine", "BeamFocusFine": "focus.fine"}
# Channels that only need this value. Uniglow does not use them: speeds, built-in programs, positions of
# a gobo, and the lower bits of functions with 8 bits.
IDLE_PRESETS = {
    "NoFunction": 0, "ColorMacro": 0, "ShutterStrobeSlowFast": 0, "GoboIndex": 0,
    "GoboIndexFine": 0, "GoboWheelFine": 0, "ColorWheelFine": 0, "ShutterIrisFine": 0,
    **{f"Speed{name}FastSlow": 0 for name in ("PanTilt", "Pan", "Tilt")},
    **{f"Speed{name}SlowFast": 255 for name in ("PanTilt", "Pan", "Tilt")},
}

# Scenes would start the fog with the brightness, and the flash limit does not fit lasers.
OTHER_KINDS = {"Laser", "Smoke", "Hazer", "Fan"}

Range = collections.namedtuple("Range", "low high preset text aliases")
# What a channel does. Without a function, it always gets the value.
Channel = collections.namedtuple("Channel", "name function value settings ranges", defaults=(None, 0, {}, ()))


class Unsupported(Exception):
    """Uniglow does not support this completely, or it is not clear how."""


def matches(pattern, text):
    return re.search(pattern, text, re.I) is not None


def middle(part):
    return (part.low + part.high) // 2


def value_in(part):
    """A value that is safely inside of the range. The ends are usual for the first and the last one."""
    return 0 if part.low == 0 else 255 if part.high == 255 else middle(part)


def find(ranges, value):
    return next((part for part in ranges if part.low <= value <= part.high), None)


# --- Single channels ---

IDLE = (r"^(no|not|without) ?(function|func\b|functional|effect|macro|program|rotation|movement|strobe|fade|pattern|action|"
        r"prism|frost|selection|sync|use|used|gobo|color|colour|auto|sound|chase)|"
        r"^(nothing|none|null|no|unused|empty|standard|normal|neutral|default|reserved|ignore|inactive|idle)\b|"
        r"^(off|disabled?|stop|stopped|static)$|(macro|effect|program|strobe|prism|frost|fan|sound|music|fog)s? off$|"
        r"^(tracking|max(\.|imum)? speed|full ?speed)\b|^snap$|^no (motor )?speed|"
        r"(from|set in|set on) (the )?(menu|display|control menu|unit|fixture)|"
        r"^(sound|music|mic|auto)[\w -]* off( ?\(.*)?$|^fan[\w ]* auto|"
        r"^((rgb|rgbw|rgba|cmy|dmx|dimmer|dimming|manual)( (mode|control|controlled))?)$|^by dmx|^manual")
DANGER = r"\breset|lamp|laser|calibrat|reboot|restart|\btest"
# These do nothing as long as the function that they belong to is not used.
HARMLESS = (r"\bfade|fading|sensitiv|\bfan\b|\bdelay|dim\w* ?(speed|mode|curve|response)|\bcurve|"
            r"(led|pwm|refresh)[\w ]*(frequency|rate)|(macro|prog\w*|effect|fx|chase\w*|show|auto)[\w /-]*speed")
DARK = r"\b(closed?|black ?-?out|shutterclose|no (light|output)|(leds?|lights?|lamp|shutter)( turn)? off|dark|black)\b"
STROBE = r"strob|flash|puls|random|lightning|ramp|blink|twinkle|sound|music|auto|macro|program|effect|sequence|thunder"


def is_idle(part):
    if matches(rf"{DANGER}|\bis on\b", part.text):
        return False
    if part.high - part.low >= 50 and matches("^(dimmer|dimming)$", part.text):
        return False  # rather the light itself than a mode
    if part.preset in ("NoFunction", "RotationStop", "PrismEffectOff"):
        return True
    return not part.preset.startswith("Reset") and matches(IDLE, part.text) and not matches(DARK, part.text)


def idle(channel, name, ranges, default):
    """The value that keeps a channel without a function for Uniglow from doing anything."""
    if not ranges:
        raise Unsupported("channel without a description")
    dims = r"\bdim(mer|ming)?\b(?!.?(speed|mode|curve|resp|fade|delay))"
    if matches(dims, name) and not matches("speed of", name) or any(
            part.high - part.low >= 50 and matches(rf"{dims}.*(\d|min|dark)", part.text) for part in ranges):
        raise Unsupported("light among other functions")
    usual = find(ranges, default)
    if usual and is_idle(usual):
        return Channel(name, value=default, ranges=ranges)
    other = next((part for part in ranges if is_idle(part)), None)
    if other:
        return Channel(name, value=value_in(other), ranges=ranges)
    is_speed = (channel.findtext(NAMESPACE + "Group") == "Speed"
                and not matches(r"strob|flash|\brate\b|shutter|rotat|spin|gobo|prism|colou?r", name))
    if is_speed or matches(HARMLESS, name) and not matches(r"cross|x-?fade|strob", name):
        if matches(f"{DANGER}|{DARK}|strob|rotat", ranges[0].text) or ranges[0].preset.startswith(("Reset", "Strobe", "Lamp")):
            raise Unsupported("unclear idle value")
        # Otherwise, heads would follow slowly.
        moves = matches(r"pan|tilt|p/t|move|motor|head|vector", name) and not matches("macro|prog|effect|auto", name)
        rises = len(ranges) == 1 and (ranges[0].preset == "SlowToFast" or matches(r"(slow|min).*(fast|max)", ranges[0].text))
        return Channel(name, value=255 if moves and rises else 0, ranges=ranges)
    raise Unsupported("unclear idle value")


def is_full(ranges):
    """True if the channel does the same everywhere, except for an optional end that turns it off."""
    if not ranges or ranges[-1].high != 255:
        return False
    if len(ranges) == 1:
        return ranges[0].low == 0 and not matches(STROBE, ranges[0].text)
    return (len(ranges) == 2 and ranges[0].low == 0 and ranges[0].high <= 5
            and matches(rf"^off$|^0 ?%?$|{IDLE}|{DARK}", ranges[0].text) and not matches(STROBE, ranges[1].text))


def falls(part):
    """True if a higher value means less, False if it means more, None if the text does not tell."""
    if part.preset in ("FastToSlow", "BigToSmall", "FarToNear"):
        return True
    if part.preset in ("SlowToFast", "SmallToBig", "NearToFar"):
        return False
    numbers = re.search(r"(\d+) ?(%|°|k\b|deg\w*)? ?(-|–|to|>|->|=>|\.\.+|~|→|\.)+ ?(\d+)", part.text, re.I)
    if numbers and int(numbers[1]) != int(numbers[4]):
        return int(numbers[1]) > int(numbers[4])
    more = r"(max|bright|open|wide|big|large|far|full|on\b|fast|hard)"
    less = r"(min|dark|black|clos|narrow|small|near|off\b|slow)"
    to = r"\w*\.?\W*(to|-|–|>|->|→|\.\.+|…|~|<)\W*"
    for pattern, result in ((less + to + more, False), (more + to + less, True)):
        if matches(pattern, part.text):
            return result
    if matches(f"{less}.*{more}", part.text) != matches(f"{more}.*{less}", part.text):
        return matches(f"{more}.*{less}", part.text)
    if matches(r"increas", part.text) != matches(r"decreas", part.text):
        return matches(r"decreas", part.text)
    return None


DIMS = r"dim|intens|bright|master|\b0 ?%? ?(-|–|to|>|->|\.\.+|~)+ ?100 ?%?|100 ?%? ?(-|–|to|>|->|\.\.+|~)+ ?0\b"


def dimmer_range(ranges):
    """The values for off, the darkest and the brightest light, or None."""
    dims = [part for part in ranges
            if part.high - part.low >= 50 and not part.preset.startswith(("Strobe", "Pulse", "Ramp"))
            and matches(DIMS, part.text)
            and not matches(STROBE, re.sub(r"(no|without) strobe", "", part.text, flags=re.I))]
    if len(dims) != 1:
        return None
    low, high = dims[0].low, dims[0].high
    if falls(dims[0]):
        low, high = high, low
    dark = next((part for part in ranges
                 if part.preset == "ShutterClose" or matches(rf"{DARK}|^off$", part.text)), None)
    if not dark and min(low, high) > 0 and not falls(dims[0]):
        # Otherwise, it would stay unclear whether the light gets dark.
        dark = find(ranges, 0)
        if not dark or len(ranges) > 2 or not is_idle(dark):
            return None
    return [value_in(dark) if dark else low, low, high]


def is_strobe(part):
    return part.preset.startswith(("Strobe", "Pulse", "Ramp")) or matches(STROBE, part.text)


def convert_shutter(name, ranges, default):
    closed = next((part for part in ranges if part.preset == "ShutterClose"), None) or next(
        (part for part in ranges
         if matches(DARK, part.text) and not part.preset and not matches(r"no flash|>|open", part.text)), None)

    for part in ranges:
        if part.preset == "ShutterOpen" and (matches("blinder|^strobe (on|effect)$", part.text)
                                             or matches(DARK, part.text) and not matches("open|no |on", part.text)):
            raise Unsupported("shutter with contradictory values")
    if closed and is_idle(closed):
        raise Unsupported("shutter with contradictory values")

    def opens(part):
        if part.preset == "ShutterOpen":
            return True
        if part.preset or part is closed:
            return False
        if matches(r"^(no|without) (strob|flash)|strob\w*( effect| function)? (off|open)$", part.text):
            return True
        if matches(r"\bopen|^on$|^full on$|^(led|light|lamp)s? on\b", part.text):
            return not is_strobe(part) and not matches(r"clos|->|>|slow|fast|linear|iris", part.text)
        return not closed and (is_idle(part) or matches("^off$", part.text) and matches("strob|flash", name))

    if matches("duration", name) and len(ranges) == 1:
        return Channel(name, ranges=ranges)  # of a strobe that is off
    settings = {}
    dims = dimmer_range(ranges)
    if dims:
        settings["dims"] = dims  # only if there is no other dimmer
    is_open = [part for part in ranges if opens(part)]
    if is_open:
        named = [part for part in is_open if part.preset == "ShutterOpen"]
        preferred = find(is_open, default) or (named or is_open)[0]
        if closed:
            values = {"shutterOpen": value_in(preferred), "shutterClosed": value_in(closed)}
            return Channel(name, "shutter", 0, {**settings, "shutter": values}, ranges)
        return Channel(name, None, value_in(preferred), settings, ranges)
    if dims:
        return Channel(name, "dimmer", 0, {"dimmer": dims}, ranges)
    if len(ranges) == 1 and ranges[0].low == 0 and is_strobe(ranges[0]) and falls(ranges[0]) is False:
        return Channel(name, None, 0, settings, ranges)  # does not strobe at 0
    raise Unsupported("shutter without a clear open value")


def convert_intensity(channel, name, ranges, is_fine):
    color = channel.findtext(NAMESPACE + "Colour") or ""
    if color not in ("", "Generic") and color not in COLORS:
        raise Unsupported(f"color {color}")
    if color in COLORS:
        if not is_full(ranges) or falls(ranges[-1]):
            raise Unsupported("color with other functions")
        return Channel(name, COLORS[color] + (".fine" if is_fine else ""), ranges=ranges)
    if matches("curve|speed|mode|delay|fade|response", name):
        return None
    if not matches("dim|master|intens|bright", name):
        raise Unsupported("unknown light")
    if is_fine:
        return Channel(name, "dimmer.fine", ranges=ranges)
    if is_full(ranges) and not falls(ranges[-1]):
        return Channel(name, "dimmer", ranges=ranges)
    dims = dimmer_range(ranges)
    if not dims:
        raise Unsupported("dimmer with other functions")
    return Channel(name, "dimmer", 0, {"dimmer": dims}, ranges)


def convert_gobos(name, ranges):
    first = find(ranges, 0)
    if matches("strobe|shutter|reset|colou?r", name) or not first or matches(DANGER, first.text) or any(
            matches("select|preset", part.text) for part in ranges):
        raise Unsupported("gobo channel without a clear list")
    gobos, names = [], set()
    for part in ranges:
        if part.preset not in ("GoboMacro", "") or not part.preset and not matches(r"gobo|open|pattern", part.text):
            continue
        if matches(r"->|shak|rainbow|scroll|cycl|rotat|spin|chang|swap|bounce|speed|slow|fast|\bcw|ccw|sound|auto|"
                   r"random|flow|index", part.text):
            continue
        if matches("open|no gobo", part.text) and any(matches("open|no gobo", gobo[0]) for gobo in gobos):
            continue
        base, number = short(part.text or "Gobo", MAX_GOBO_BYTES), 1
        text = base
        while text in names:
            number += 1
            text = f"{short(base, MAX_GOBO_BYTES - 1 - len(str(number)))} {number}"
        names.add(text)
        gobos.append([text, value_in(part)])
    if len(gobos) < 2 or first.preset.startswith(("Rotation", "GoboShake", "Reset")):
        raise Unsupported("gobo channel without a clear list")
    if len(gobos) > MAX_GOBOS:
        raise Unsupported(f"more than {MAX_GOBOS} gobos")
    return Channel(name, "gobo", 0, {"gobos": gobos}, ranges)


def short(text, size):
    return text.encode()[:size].decode(errors="ignore").strip()


def convert_rotation(name, ranges, function):
    turns = [part for part in ranges if not matches(r"stop|no rot|bounce|shak|swing|random|index|\d ?°", part.text)
             and (matches("^Rotation(Counter)?Clockwise", part.preset)
                  or not part.preset and falls(part) is not None
                  and matches(r"rotat|spin|\bcw|ccw|clock|scroll|forward|backward", part.text))
             and part.high - part.low >= 10]
    stops = [part for part in ranges if part not in turns
             and (part.preset in ("RotationStop", "RotationIndexed") or is_idle(part)
                  or matches(r"^(stop|no rot|index|fixed|open)", part.text))]
    if not turns or not stops:
        raise Unsupported("rotation without a clear stop")
    turn = turns[0]
    backwards = "FastToSlow" in turn.preset or not turn.preset and falls(turn)
    low, high = (turn.high, turn.low) if backwards else (turn.low, turn.high)
    return Channel(name, function, 0, {"beam": {"stop": value_in(stops[0]), "low": low, "high": high}}, ranges)


def convert_prism(name, ranges):
    off = find(ranges, 0)
    on = [part for part in ranges if part is not off and (
        part.preset == "PrismEffectOn" or not part.preset and matches(r"prism|^on$|facet|^in\b|effect on|insert", part.text)
        and not matches(r"rot|spin|\bcw|macro|shak|off|no |out", part.text))]
    if not on or not off or not (is_idle(off) or matches(r"^(open|off|no |out)|off$|open$", off.text)):
        raise Unsupported("prism without clear values")
    return Channel(name, "prism", 0, {"beam": {"low": 0, "high": value_in(on[0])}}, ranges)


def continuous(ranges):
    """The only range that changes something step by step, and the first range."""
    parts = [part for part in ranges if part.high - part.low >= 100
             and not matches(rf"{STROBE}|no func|unused|cycl", part.text) and not is_strobe(part)]
    if len(parts) != 1:
        raise Unsupported("unclear range of the beam")
    return parts[0], find(ranges, 0)


def convert_beam(name, ranges, function):
    part, first = continuous(ranges)
    down = falls(part)
    low, high = (part.high, part.low) if down else (part.low, part.high)
    if function == "iris":
        # An iris in the wrong direction would make the light dark.
        if first is not part and matches("open|max", first.text):
            low, high = part.high, part.low
        elif down is None:
            raise Unsupported("iris without a clear direction")
        return Channel(name, "iris", 0, {"beam": {"low": low, "high": high}}, ranges)
    if function == "frost":
        if down or first is not part and not (is_idle(first) or matches("^open|^off", first.text)):
            raise Unsupported("frost without a clear start")
        return Channel(name, "frost", 0, {"beam": {"low": 0, "high": part.high}}, ranges)
    return Channel(name, function, 0, {"beam": {"low": low, "high": high, "rest": 0.5}}, ranges)


def convert_warm_filter(name, ranges):
    first, last = find(ranges, 0), ranges[-1]
    kelvins = [int(number) for number in re.findall(r"(\d{4,5}) ?°? ?k", first.text, re.I)]
    if not matches("cto", name):
        raise Unsupported("unclear color temperature")
    gets_warm = len(kelvins) == 2 and kelvins[0] > kelvins[1]
    if first is last and (gets_warm or not matches(r">|\bk\b", first.text)):
        return Channel(name, "colorTemperature", ranges=ranges)
    if (len(ranges) == 2 and (is_idle(first) or matches("^open|^off", first.text))
            and not falls(last) and last.high - last.low >= 100):
        return Channel(name, "colorTemperature", 0, {"beam": {"low": last.high, "high": 0, "rest": 1}}, ranges)
    raise Unsupported("unclear color temperature")


def read_range(part):
    aliases = tuple((alias.get("Mode"), alias.get("Channel")) for alias in part.findall(NAMESPACE + "Alias"))
    return Range(int(part.get("Min")), int(part.get("Max")), part.get("Preset") or "",
                 " ".join((part.text or "").split()), aliases)


def convert_channel(channel):
    name = " ".join((channel.get("Name") or "").split())
    preset = channel.get("Preset") or ""
    if preset:
        if preset in IDLE_PRESETS:
            return Channel(name, value=IDLE_PRESETS[preset])
        if preset not in PRESETS:
            raise Unsupported(f"preset {preset}")
        function = PRESETS[preset]
        if isinstance(function, str):
            return Channel(name, function)
        return Channel(name, function[0], 0, {"beam": function[1]})

    ranges = sorted(read_range(part) for part in channel.findall(NAMESPACE + "Capability"))
    element = channel.find(NAMESPACE + "Group")
    group = (element.text if element is not None else "") or ""
    is_fine = element is not None and element.get("Byte") == "1" or matches(r"\bfine\b|16 ?bit", name)
    default = int(channel.get("Default") or 0)
    if not ranges:
        raise Unsupported("channel without a description")
    if is_fine and len(ranges) > 1:
        raise Unsupported("unknown fine channel")
    presets = {part.preset for part in ranges}

    if group == "Intensity":
        result = convert_intensity(channel, name, ranges, is_fine)
        if result:
            return result
    if group in ("Pan", "Tilt") and not matches("speed|time", name):
        if not is_fine and (not is_full(ranges) or matches("contin|rot|endless|infinit|macro", name + ranges[-1].text)):
            raise Unsupported("movement with other functions")
        return Channel(name, group.lower() + (".fine" if is_fine else ""), ranges=ranges)
    if is_fine:
        for function in ("zoom", "focus"):
            if matches(function, name):
                return Channel(name, f"{function}.fine", ranges=ranges)
        if group in ("Gobo", "Colour", "Beam", "Prism"):
            return Channel(name, ranges=ranges)  # only the lower bits of a function with 8 bits
        raise Unsupported("unknown fine channel")
    if group == "Shutter" and not matches("iris", name) or group != "Gobo" and presets & {"ShutterOpen", "ShutterClose"}:
        return convert_shutter(name, ranges, default)
    if group == "Gobo":
        if "GoboMacro" not in presets and matches("shak", name):
            return idle(channel, name, ranges, default)
        if "GoboMacro" not in presets and matches("rot|index|spin", name):
            return convert_rotation(name, ranges, "goboRotation")
        return convert_gobos(name, ranges)
    if group == "Prism":
        return convert_rotation(name, ranges, "prismRotation") if matches("rot|index|spin", name) else convert_prism(name, ranges)
    if group == "Colour":
        if matches(r"cto|ctc|ctb|temp", name):
            try:
                return convert_warm_filter(name, ranges)
            except Unsupported:
                if "ColorMacro" not in presets and is_idle(find(ranges, 0) or ranges[-1]):
                    return Channel(name, ranges=ranges, settings={"temperature": True})
                raise
        first = find(ranges, 0)
        colors = sum(part.preset in ("ColorMacro", "ColorDoubleMacro") for part in ranges)
        is_wheel = matches(r"wheel|^colou?rs?( macros?| presets?)?( ?\d)?$", name)
        if is_wheel and len(ranges) >= 3 or colors >= 3:
            if (not first or first.preset.startswith(("Rotation", "Reset"))
                    or matches(rf"{STROBE}|{DANGER}|change", first.text)):
                raise Unsupported("color wheel without a clear start")
            return Channel(name, "colorWheel", 0, {} if matches("wheel", name) else {"macros": True}, ranges)
        return idle(channel, name, ranges, default)
    if group == "Beam" or matches("iris", name) or group == "Effect" and matches("^(zoom|focus|frost)", name):
        for function in ("zoom", "focus", "iris", "frost"):
            if matches(function, name) and not matches("macro|auto|speed|mode", name):
                return convert_beam(name, ranges, function)
    return idle(channel, name, ranges, default)


# --- Modes ---

def find_sections(channels, heads):
    """Returns the number of sections and the section of each channel, where 0 means all of them."""
    def base(channel):
        return channel.function.split(".")[0]

    functions = [channel.function for channel in channels if channel.function and not channel.function.endswith(".fine")]
    counts = collections.Counter(functions)
    if max((count for function, count in counts.items() if function in LIGHTS), default=0) < 2:
        return 1, [1] * len(channels)

    lit = [head for head in heads if any(channels[i].function and base(channels[i]) in LIGHTS for i in head)]
    owners = [[number for number, head in enumerate(lit, 1) if i in head] for i in range(len(channels))]
    if len(lit) > 1 and len({tuple(head) for head in lit}) == len(lit) and max(counts.values()) >= 2:
        sections = [owner[0] if len(owner) == 1 else 0 for owner in owners]
        if all(section or not channel.function or base(channel) not in LIGHTS - {"dimmer"}
               for channel, section in zip(channels, sections)):
            return len(lit), sections

    # Equal parts follow each other, or their channels are sorted by color.
    count = max(count for function, count in counts.items() if function in LIGHTS)
    seen = collections.Counter()
    sections = []
    for channel in channels:
        function = channel.function
        if not function or counts[base(channel)] == 1:
            if function and base(channel) in LIGHTS - {"dimmer"}:
                raise Unsupported("uneven sections")
            sections.append(0)
            continue
        if counts[base(channel)] != count:
            raise Unsupported("uneven sections")
        seen[function] += 1
        sections.append(seen[function])
    return count, sections


def merge(settings, name, value):
    if settings.setdefault(name, value) != value:
        raise Unsupported(f"different values for {name}")


def settle(channel, functions, has_dimmer):
    """Decides what depends on the other channels of the mode."""
    mixes = {"red", "green", "blue"} <= functions or FILTERS <= functions
    if "dims" in channel.settings and not has_dimmer:
        return channel._replace(function="dimmer", value=0, settings={"dimmer": channel.settings["dims"]})
    if channel.function == "colorWheel" and mixes:
        first = find(channel.ranges, 0)
        is_open = first and (is_idle(first) or matches(r"^off\b|open|no colou?r|^rgb", first.text))
        is_white = first and matches("open|white", first.text)
        if is_open and "macros" not in channel.settings or is_white and FILTERS <= functions:
            return channel
        if is_open:
            return channel._replace(function=None, value=0, settings={})
        other = next((part for part in channel.ranges if is_idle(part)), None)
        if not other:
            raise Unsupported("color programs without a clear idle value")
        return channel._replace(function=None, value=value_in(other), settings={})
    if "macros" in channel.settings and matches("prog|auto|show|function|paddle|position|speed|jump|effect", channel.name):
        raise Unsupported("colors among programs")
    if "temperature" in channel.settings and not mixes:
        raise Unsupported("unclear color temperature")
    return channel


def convert_mode(mode, converted, physical):
    name = mode.get("Name")
    members = sorted(mode.findall(NAMESPACE + "Channel"), key=lambda element: int(element.get("Number")))
    if [int(element.get("Number")) for element in members] != list(range(len(members))) or not members:
        raise Unsupported("gaps between the channels")
    if len(members) > MAX_CHANNELS:
        raise Unsupported(f"more than {MAX_CHANNELS} channels")
    channels = []
    for element in members:
        channel = converted.get(element.text)
        if channel is None:
            raise Unsupported("unknown channel")
        if isinstance(channel, Unsupported):
            raise channel
        channels.append(channel)

    functions = {channel.function for channel in channels if channel.function}
    channels = [settle(channel, functions, "dimmer" in functions) for channel in channels]
    functions = {channel.function for channel in channels if channel.function}
    if not functions & (LIGHTS | {"shutter", "colorWheel"}):
        raise Unsupported("no light")
    # Yellow alone is a light of its own, which Uniglow does not know.
    if functions & FILTERS and (not FILTERS <= functions or functions & {"red", "green", "blue"}):
        raise Unsupported("colors that are neither RGB nor CMY")
    used = {element.text for element in members}
    for channel in channels:
        part = find(channel.ranges, channel.value) if not channel.function else None
        if part and any(alias[0] == name and alias[1] in used for alias in part.aliases):
            raise Unsupported("channels that change their meaning")

    heads = [sorted({int(element.text) for element in head.findall(NAMESPACE + "Channel")})
             for head in mode.findall(NAMESPACE + "Head")]
    if any(number >= len(channels) for head in heads for number in head):
        raise Unsupported("unknown channel")
    count, sections = find_sections(channels, heads)
    if count > MAX_SECTIONS:
        raise Unsupported(f"more than {MAX_SECTIONS} sections")

    settings = {}
    places, tokens = {}, []
    for channel, section in zip(channels, sections):
        function = channel.function
        if not function:
            tokens.append(f"={channel.value}" if channel.value else "-")
            continue
        if section == 0 and function not in SHAREABLE and function != "dimmer.fine":
            section = 1  # the same as for a whole fixture without sections
        if (function, section) in places:
            raise Unsupported(f"second {function.split('.')[0]}")
        places[function, section] = len(tokens)
        tokens.append(f"{function}@{section}" if count > 1 and section else function)
        for key in ("dimmer", "shutter", "gobos"):
            if key in channel.settings:
                merge(settings, key, channel.settings[key])
            elif key == function:
                merge(settings, key, None)
        if function in ("iris", "frost", "zoom", "focus", "prism", "goboRotation", "prismRotation", "colorTemperature"):
            merge(settings, f"beam.{function}", channel.settings.get("beam"))

    for (function, section), place in places.items():
        if not function.endswith(".fine"):
            continue
        if (function[:-5], section) not in places:
            raise Unsupported("fine channel without its function")
        if function == "dimmer.fine" and settings.get("dimmer"):
            tokens[place] = "-"  # a dimmer with its own range has 8 bits
    if sum(not function.endswith(".fine") for function, _ in places) > MAX_FUNCTIONS:
        raise Unsupported(f"more than {MAX_FUNCTIONS} functions")
    if sum(token.startswith("=") for token in tokens) > MAX_FIXED:
        raise Unsupported(f"more than {MAX_FIXED} fixed values")
    if count > 1 and {int(token.split("@")[1]) for token in tokens if "@" in token} != set(range(1, count + 1)):
        raise Unsupported("uneven sections")

    extras = dict(settings.get("shutter") or {})
    if settings.get("dimmer"):
        extras |= zip(("dimmerOff", "dimmerLow", "dimmerHigh"), settings["dimmer"])
    own = mode.find(NAMESPACE + "Physical")
    extras |= angles(physical if own is None else own, functions)
    beam = {key[5:]: value for key, value in settings.items() if key.startswith("beam.") and value}
    if beam:
        extras["beam"] = beam
    if settings.get("gobos"):
        extras["gobos"] = settings["gobos"]
    if count > 1:
        extras["sections"] = count
    return [" ".join(name.split()), " ".join(tokens), *([extras] if extras else [])]


def angles(physical, functions):
    focus = physical.find(NAMESPACE + "Focus") if physical is not None else None
    result = {}
    for function in ("pan", "tilt"):
        angle = round(float((focus.get(f"{function.title()}Max") if focus is not None else None) or 0))
        # Without a value, the usual range of Uniglow applies.
        if function in functions and angle in ANGLES:
            result[f"{function}Range"] = angle
    return result


# --- Files ---

def convert_file(path):
    """Returns the fixture, its authors, and the reasons for the modes that were left out."""
    root = ElementTree.parse(path).getroot()
    maker, model, kind = (" ".join(root.findtext(NAMESPACE + name).split()) for name in ("Manufacturer", "Model", "Type"))
    authors = root.findtext(f"{NAMESPACE}Creator/{NAMESPACE}Author") or ""
    converted = {}
    for channel in root.findall(NAMESPACE + "Channel"):
        try:
            converted[channel.get("Name")] = convert_channel(channel)
        except Unsupported as problem:
            converted[channel.get("Name")] = problem
    modes, problems = [], []
    for mode in root.findall(NAMESPACE + "Mode"):
        try:
            if kind in OTHER_KINDS:
                raise Unsupported(f"type {kind}")
            modes.append(convert_mode(mode, converted, root.find(NAMESPACE + "Physical")))
        except Unsupported as problem:
            problems.append((mode.get("Name"), str(problem)))
    modes.sort(key=lambda mode: mode[1].count(" "))
    return [maker, model, kind, modes], authors, problems


def write_library(fixtures):
    """One fixture per line, so that changes are easy to compare."""
    fixtures = sorted(fixtures, key=lambda fixture: (fixture[0].lower(), fixture[1].lower()))
    lines = ",\n".join(json.dumps(fixture, ensure_ascii=False, separators=(",", ":")) for fixture in fixtures)
    return f"[\n{lines}\n]\n"


def without_address(author):
    return " ".join(re.sub(r"[<(]?\S+@\S+[>)]?", "", author).split())


def main(arguments):
    if not arguments or arguments[1:] not in ([], ["--report"]):
        print(__doc__, file=sys.stderr)
        return 2
    directory = pathlib.Path(arguments[0])
    commit = subprocess.run(["git", "-C", directory, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
    if commit != COMMIT:
        print(f"import_fixtures: {directory} is not at the commit {COMMIT} of QLC+", file=sys.stderr)
        return 1
    fixtures, authors, reasons, modes = [], set(), collections.Counter(), 0
    for path in sorted((directory / "resources/fixtures").rglob("*.qxf")):
        fixture, author, problems = convert_file(path)
        for mode, problem in problems:
            reasons[problem] += 1
            if arguments[1:]:
                print(f"{fixture[0]} {fixture[1]}, {mode}: {problem}")
        if fixture[3]:
            fixtures.append(fixture)
            modes += len(fixture[3])
            authors.add(without_address(author))
    (LIBRARY / "fixtures.json").write_text(write_library(fixtures), encoding="utf-8")
    (LIBRARY / "AUTHORS").write_text("".join(f"{name}\n" for name in sorted(authors - {""}, key=str.lower)), encoding="utf-8")
    shutil.copyfile(directory / "COPYING", LIBRARY / "LICENSE")
    for reason, count in reasons.most_common():
        print(f"{count:5} modes left out: {reason}")
    print(f"{len(fixtures)} fixtures with {modes} modes")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))

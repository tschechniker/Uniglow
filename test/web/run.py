#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests the real interface with Firefox: export and import of shows, updates, the search for a light and effects for the beam.

Uses only the Python standard library and an installed Firefox.

Usage: pio run -e native && test/web/run.py [unittest options]
The environment variables UNIGLOW_BINARY and FIREFOX select other programs.
"""

import copy
import importlib.util
import http.client
import json
import os
import pathlib
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts"))
from screenshots import Browser, TIMEOUT, uniglow  # noqa: E402

HELPERS = """
    const element = (text) => [...document.querySelectorAll('#view button')].find((b) => b.textContent === text);
    const until = async (accept) => {
      for (let i = 0; i < 400; ++i) {
        const value = accept();
        if (value) return value;
        await new Promise((resolve) => setTimeout(resolve, 25));
      }
      throw `timeout: ${document.querySelector('#view').innerText.slice(-600)}`;
    };
    const problems = () => [...document.querySelectorAll('#view .warnings p')].map((p) => p.textContent);
    const input = document.querySelector('#view textarea:not([readonly])');
"""

PAR = {"id": 1, "name": "PAR", "address": 1, "footprint": 4,
       "channels": [{"type": "dimmer", "channel": 1}, {"type": "red", "channel": 2},
                    {"type": "green", "channel": 3}, {"type": "blue", "channel": 4}]}
SMALL = {
    "fixtures": [PAR],
    "groups": [{"id": 1, "name": "All", "fixtures": [1]}],
    "scenes": [{"name": "Warm", "parts": ["color"], "gradients": [{"colors": ["#ff8000", "#ff0000"]}],
                "targets": [{"group": 1, "gradient": 0}]},
               {"name": "On", "parts": ["brightness"], "targets": [{"group": 1, "base": {"dimmer": 1}}]}],
}


class WebTest(unittest.TestCase):
    """Starts Uniglow for each test and opens a page of the interface."""

    page = ""

    def setUp(self):
        data = tempfile.TemporaryDirectory()
        self.addCleanup(data.cleanup)
        program = uniglow(data.name)
        self.port = program.__enter__()
        self.addCleanup(program.__exit__, None, None, None)
        self.format = self.api("GET", "/api/state")["format"]
        self.browser.open(f"http://localhost:{self.port}/#/{self.page}", 390, 844, 1)
        # Otherwise, the page asks before it closes because of the text in it.
        self.addCleanup(self.browser.run,
                        "for (const text of document.querySelectorAll('textarea')) text.value = '';")

    @classmethod
    def setUpClass(cls):
        cls.profile = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.profile.cleanup)
        cls.browser = Browser(cls.profile.name)
        cls.addClassCleanup(cls.browser.close)

    def api(self, method, path, body=None):
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=TIMEOUT)
        try:
            connection.request(method, path, None if body is None else json.dumps(body),
                               {"Content-Type": "application/json"})
            response = connection.getresponse()
            content = json.loads(response.read())
            self.assertLess(response.status, 300, content)
            return content
        finally:
            connection.close()

    def names(self, kind):
        return [entry["name"] for entry in self.api("GET", f"/api/{kind}")]


class ShowTest(WebTest):
    page = "advanced"

    def export(self):
        return json.loads(self.browser.run(HELPERS + """
            element('Export the show').click();
            return (await until(() => element('Copy')?.checkVisibility()
              && document.querySelector('#view textarea[readonly]'))).value;"""))

    def check(self, show):
        """Pastes a show and returns the problems, also those with the current show."""
        text = show if isinstance(show, str) else json.dumps({"uniglow": self.format, **show})
        return self.browser.run(HELPERS + """
            input.value = args[0];
            input.dispatchEvent(new Event('input'));
            element('Check').click();
            await until(() => !input.disabled && (problems().length > 0 || element('Import')));
            return problems();""", text)

    def start(self, replace=False, settings=False):
        """Imports the checked show and returns the problems."""
        return self.browser.run(HELPERS + """
            if (args[1]) document.querySelector('#view .check input').click();
            if (args[0]) element('Replace the show').click();
            if (element('Import').disabled) return problems();
            element('Import').click();
            if (args[0]) (await until(() => document.querySelector('dialog .danger'))).click();
            await until(() => !input.disabled && (input.value === '' || problems().length > 0));
            return problems();""", replace, settings)

    @staticmethod
    def without_ids(show):
        """Replaces each id by its place in the file."""
        show = copy.deepcopy(show)
        lights, groups = {}, {}
        for fixture in show["fixtures"]:
            lights.setdefault(fixture.pop("id"), len(lights))
            for section in fixture.get("sections", []):
                lights.setdefault(section["id"], len(lights))
                section["id"] = lights[section["id"]]
        for group in show["groups"]:
            groups[group.pop("id")] = len(groups)
            group["fixtures"] = [lights[light] for light in group["fixtures"]]
        for scene in show["scenes"]:
            for target in scene["targets"]:
                kind, ids = ("group", groups) if "group" in target else ("fixture", lights)
                target[kind] = ids[target[kind]]
        for switch in show["switches"]:
            for channel in switch["channels"]:
                channel["fixture"] = lights[channel["fixture"]]
        return show

    def add_special_entries(self):
        bar = self.api("POST", "/api/fixtures", {
            "name": "Bar", "address": 500, "footprint": 13, "shutterOpen": 200, "shutterClosed": 3,
            "dimmerLow": 8, "dimmerHigh": 134, "sections": [{"name": "Left"}, {"name": ""}],
            "channels": [{"type": "dimmer", "channel": 1},
                         *({"type": color, "channel": 2 + i + 3 * section, "section": section + 1}
                           for section in range(2) for i, color in enumerate(("red", "green", "blue"))),
                         {"type": "zoom", "channel": 8, "fine": 9, "section": 1},
                         {"type": "gobo", "channel": 10, "section": 1},
                         {"type": "fixed", "channel": 13, "value": 77}],
            "beam": {"zoom": {"low": 200, "high": 10, "rest": 0.3}},
            "gobos": [{"name": "Stars ★", "value": 42}]})
        second = bar["sections"][1]["id"]
        group = self.api("POST", "/api/groups", {"name": "Backwards", "fixtures": [second, bar["id"]]})
        self.api("POST", "/api/scenes", {
            "name": "Sections", "parts": ["color", "movement", "beam"], "fadeMs": 1234, "fadeBeats": 3,
            "automation": {"enabled": True, "energy": ["calm", "strong"]}, "dimmers": [],
            "gradients": [{"colors": ["#123456"], "cyclesPerSecond": -0.3, "beatsPerColor": 0,
                           "followsTempo": False, "spread": "random", "wholeFixtures": True}],
            "movements": [{"shape": "points", "center": [0, 0], "size": [15, 15], "rotation": 0.125, "seed": 7,
                           "hold": 0.2, "points": [[0.1, 0.2], [0.33333, 0.9]], "cyclesPerSecond": 0.7,
                           "beatsPerCycle": 4, "followsTempo": True, "spread": "row"}],
            "beams": [{"function": "gobo", "gobos": ["Stars ★", 7], "order": "random", "seed": 9,
                       "cyclesPerSecond": -0.2, "beatsPerCycle": 0, "followsTempo": False, "spread": "row"},
                      {"function": "focus", "shape": "rampUp", "low": 0.9, "high": 0.1, "cyclesPerSecond": 0.1,
                       "beatsPerCycle": 3, "followsTempo": True, "spread": "same", "wholeFixtures": True}],
            "targets": [
                {"fixture": second, "base": {"red": 0.33333}, "gradient": 0, "gradientOffset": 0.37,
                 "movement": None, "movementOffset": 0, "dimmer": None, "dimmerOffset": 0},
                {"group": group["id"], "base": {"gobo": "Stars ★", "zoom": 0.123}, "gradient": None,
                 "gradientOffset": 0, "movement": 0, "movementOffset": 0.5, "dimmer": None, "dimmerOffset": 0}]})
        self.api("POST", "/api/switches", {"name": "Fog", "mode": "momentary", "channels": [
            {"fixture": bar["id"], "channel": 13, "value": 255}]})
        settings = self.api("GET", "/api/settings")
        self.api("PUT", "/api/settings", {**settings, "maxFlashHz": 1.5})

    def test_export_and_import_keep_everything(self):
        self.add_special_entries()
        before = self.export()
        self.assertEqual(self.format, before["uniglow"])
        self.assertEqual(1.5, before["settings"]["maxFlashHz"])
        self.assertEqual(len(before["fixtures"]), len(self.check(before)))  # they share channels
        settings = self.api("GET", "/api/settings")
        self.api("PUT", "/api/settings", {**settings, "maxFlashHz": 2.5})
        self.assertEqual([], self.start(replace=True, settings=True))
        after = self.export()
        # So the references were really translated.
        self.assertTrue({f["id"] for f in before["fixtures"]}.isdisjoint(f["id"] for f in after["fixtures"]))
        self.assertEqual(self.without_ids(before), self.without_ids(after))

    def test_settings_stay_unless_chosen(self):
        show = self.export()
        show["settings"]["maxFlashHz"] = 1
        before = self.api("GET", "/api/settings")
        self.check(show)
        self.assertEqual([], self.start(replace=True))
        self.assertEqual(before, self.api("GET", "/api/settings"))

    def test_adds_a_short_show(self):
        """A file may leave out everything that has a usual value."""
        show = copy.deepcopy(SMALL)
        show["fixtures"][0]["address"] = 400
        scenes, groups = self.names("scenes"), self.names("groups")
        self.assertEqual([], self.check(show))
        self.assertEqual([], self.start())
        self.assertEqual([*scenes, "Warm", "On"], self.names("scenes"))
        self.assertEqual([*groups, "All"], self.names("groups"))
        # The ids 1 in the file must not lead to the group and fixture 1 of the old show.
        group = self.api("GET", "/api/groups")[-1]
        self.assertEqual([self.api("GET", "/api/fixtures")[-1]["id"]], group["fixtures"])
        self.assertEqual([group["id"]], self.api("GET", "/api/scenes")[-1]["groups"])

    def test_example_in_the_documentation(self):
        text = (ROOT / "docs/show-format.md").read_text().split("```json\n")[1].split("```")[0]
        self.check(text)
        self.assertEqual([], self.start(replace=True))
        self.assertEqual(["Sunset", "Full"], self.names("scenes"))

    def test_example_of_the_skill(self):
        self.check((ROOT / "skills/uniglow-setup/example.json").read_text())
        self.assertEqual([], self.start(replace=True))
        self.assertEqual(["PAR left", "PAR right", "Head left", "Head right"], self.names("fixtures"))
        self.assertIn("Breathe", self.names("scenes"))

    def test_instruction_for_an_ai(self):
        """It is the skill, and its example can be imported."""
        text, status = self.browser.run(HELPERS + """
            element('Show the instruction').click();
            const field = await until(() => [...document.querySelectorAll('#view textarea[readonly]')]
              .find((text) => text.checkVisibility()));
            const panel = field.closest('section');
            [...panel.querySelectorAll('button')].find((b) => b.textContent === 'Copy').click();
            return [field.value, panel.querySelector('[role=status]').textContent];""")
        skill = (ROOT / "skills/uniglow-setup/SKILL.md").read_text()
        self.assertTrue(text.startswith("# Set up Uniglow\n"))
        self.assertIn(text.split("\n## example.json\n")[0].strip(), skill)
        self.assertTrue(status.startswith("Copied.") or "please copy it yourself" in status, status)
        self.check(text.split("```json\n")[1].split("```")[0])
        self.assertEqual([], self.start(replace=True))

    def test_same_channels(self):
        problems = ["Fixtures “PAR”: Shares channels with Spot 1."]
        self.assertEqual(problems, self.check(SMALL))
        self.assertEqual(problems, self.start())
        self.assertEqual([], self.start(replace=True))
        self.assertEqual(["PAR"], self.names("fixtures"))
        self.assertEqual([], self.names("switches"))

    def test_rejects_wrong_files(self):
        before = self.export()
        text = json.dumps({"uniglow": self.format, **SMALL})
        entry = lambda kind, **values: {**SMALL, kind: [{**SMALL[kind][0], **values}]}  # noqa: E731
        cases = {
            "is not valid JSON. The mistake is in line 1, column 1.": "Here is your show: " + text,
            "is not valid JSON. The mistake is in line 2": text + "\nHave fun!",
            "is not valid JSON.": text[:-20],
            "is not a show": "[]",
            "is not a show ": "null",
            "has format 1,": json.dumps({**SMALL, "uniglow": 1}),
            f'has format "{self.format}",': json.dumps({**SMALL, "uniglow": str(self.format)}),
            "part “lamps”": {**SMALL, "lamps": []},
            "part “scenes”": {**SMALL, "scenes": [1]},
            "part “groups”": {**SMALL, "groups": {}},
            "65 are too many": {"scenes": SMALL["scenes"][:1] * 65},
            "Fixtures “PAR”: The id 1 is used twice.": {"fixtures": [PAR, {**PAR, "address": 9}]},
            "no controllable fixture with the id 9": entry("groups", fixtures=[9]),
            "The id 1 is listed twice": entry("groups", fixtures=[1, 1]),
            "no group with the id 7": entry("scenes", targets=[{"group": 7}]),
            "(channels)": entry("fixtures", channels=[{"type": "laser", "channel": 1}]),
            "(address)": entry("fixtures", address=0),
            "(footprint)": entry("fixtures", footprint="4"),
            "(beam)": entry("fixtures", beam={"zoom": {}}),
            "(gradients)": entry("scenes", gradients=[{}]),
            "(movements)": entry("scenes", movements=[{"size": [5, 5]}]),
            "Scenes “Warm”: A value is not allowed. (targets)": entry("scenes", gradients=[]),
            "Scenes 1: A value is not allowed. (name)": entry("scenes", name=None),
            "no channel 5": {**SMALL, "switches": [{"name": "Fog", "mode": "toggle", "channels": [
                {"fixture": 1, "channel": 5, "value": 1}]}]},
            "(tempoSpeed)": {**SMALL, "settings": {}},
        }
        for expected, show in cases.items():
            with self.subTest(expected):
                problems = self.check(show)
                self.assertTrue(any(expected.strip() in problem for problem in problems), problems)
        self.assertEqual(before, self.export())

    def test_fixture_beyond_the_last_channel(self):
        show = {"fixtures": [{**PAR, "address": 510}]}
        self.assertIn("must fit into channels 1 to 512", self.check(show)[0])
        show["fixtures"][0]["address"] = 509
        self.assertEqual([], self.check(show))
        self.assertEqual([], self.start())

    def test_reports_what_is_missing(self):
        show = copy.deepcopy(SMALL)
        show["fixtures"][0]["address"] = 400
        self.assertEqual([], self.check(show))
        self.browser.run("""
            const real = window.fetch;
            window.fetch = (path, options) => (options?.method === 'POST' && path === 'api/scenes'
              ? Promise.reject(new TypeError('offline')) : real(path, options));""")
        problems = self.start()
        self.assertIn("stopped at: Scenes “Warm”. Uniglow did not answer.", problems[0])
        self.assertEqual("Not done: Scenes “Warm”, Scenes “On”", problems[1])
        self.assertEqual("All", self.names("groups")[-1])

    def test_edits_of_others_do_not_remove_the_export(self):
        show = self.export()
        self.api("POST", "/api/groups", {"name": "New", "fixtures": []})
        self.assertEqual(show, json.loads(self.browser.run("""
            await new Promise((resolve) => setTimeout(resolve, 1000));
            return document.querySelector('#view textarea[readonly]').value;""")))

    def test_offers_no_updates_without_an_esp32(self):
        self.assertFalse(self.browser.run(HELPERS + "return element('Install').checkVisibility();"))

    def test_is_in_the_menu(self):
        self.assertEqual(["#/advanced", "Advanced"], self.browser.run("""
            const link = document.querySelector('#navigation [aria-current]');
            return [link.hash, link.textContent.trim()];"""))

    def test_files(self):
        show = {"uniglow": self.format, "fixtures": [{**PAR, "address": 400}]}
        problems = self.browser.run(HELPERS + """
            const files = new DataTransfer();
            files.items.add(new File([args[0]], 'show.json'));
            const file = document.querySelector('#view input[type=file]');
            file.files = files.files;
            file.dispatchEvent(new Event('change'));
            await until(() => element('Import'));
            return problems();""", json.dumps(show))
        self.assertEqual([], problems)

    def test_download_and_copy(self):
        show = self.export()
        name, text, status = self.browser.run(HELPERS + """
            // The browser would save the file, so look at the link instead.
            let link;
            HTMLAnchorElement.prototype.click = function () { link = this; };
            element('Download').click();
            const text = await new Promise((resolve, reject) => {
              const create = URL.createObjectURL;
              URL.createObjectURL = (blob) => { blob.text().then(resolve, reject); return create(blob); };
              element('Download').click();
            });
            element('Copy').click();
            return [link.download, text, document.querySelector('#view [role=status]').textContent];""")
        self.assertRegex(name, r"^uniglow-show-\d{4}-\d\d-\d\d\.json$")
        self.assertEqual(show, json.loads(text))
        self.assertIn(status, ("Copied", "Your browser does not allow this. The text is selected, please copy it yourself."))


class UpdateTest(WebTest):
    """Installs firmware. Instead of an ESP32, a file receives it."""

    page = "advanced"

    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.target = pathlib.Path(directory.name) / "firmware.bin"
        os.environ["UNIGLOW_SIMULATED_FIRMWARE"] = str(self.target)
        self.addCleanup(os.environ.pop, "UNIGLOW_SIMULATED_FIRMWARE")
        super().setUp()

    def install(self, first, size, end):
        return self.browser.run(HELPERS + """
            const [first, size, end] = args;
            const install = await until(() => element('Install'));
            const panel = install.closest('section');
            await until(() => panel.checkVisibility());
            const files = new DataTransfer();
            files.items.add(new File([new Uint8Array(size).fill(first)], 'uniglow-app.bin'));
            panel.querySelector('input').files = files.files;
            install.click();
            const dialog = document.querySelector('dialog');
            const question = dialog.textContent;
            dialog.querySelector('[value=yes]').click();
            const status = await until(() => {
              const { textContent } = panel.querySelector('[role=status]');
              return textContent.includes(end) && textContent;
            });
            return [question, status, install.disabled];""", first, size, end)

    def test_installs(self):
        question, _, disabled = self.install(0xE9, 200000, "Installed.")
        self.assertIn("uniglow-app.bin will be installed", question)
        self.assertFalse(disabled)
        self.assertEqual(b"\xe9" * 200000, self.target.read_bytes())

    def test_wrong_file(self):
        self.install(0, 200000, "The installation failed")
        self.assertFalse(self.target.exists())


class BeamEffectTest(WebTest):
    page = "scenes/20"  # Stars, with a zoom, a gobo and a slow rotation
    HELPERS = HELPERS + """
        const setting = (name) => document.querySelector(`#view .setting[data-key="${name}"]`);
        const mode = (name, text) => [...setting(name).querySelectorAll('.chip')].find((b) => b.textContent === text);
        const change = (control, value) => {
          control.value = value;
          control.dispatchEvent(new Event(control.type === 'range' ? 'input' : 'change'));
        };
        const control = (name, label) => [...setting(name).querySelectorAll('label')]
          .find((l) => l.firstChild.textContent === label).querySelector('select, input');
        const save = async () => {
          await until(() => element('Save').ariaDisabled === 'false');
          element('Save').click();
          await until(() => element('Save').ariaDisabled === 'true');
        };
    """

    def edit(self, script):
        """Runs the script, saves the scene and returns it."""
        self.browser.run(f"{self.HELPERS} await until(() => setting('gobo')); {script} await save();")
        return self.api("GET", "/api/scenes/20")

    def test_wave(self):
        scene = self.edit("""
            mode('zoom', 'Effect').click();
            change(control('zoom', 'Shape'), 'triangle');
            change(control('zoom', 'From'), 40);
            change(control('zoom', 'To'), 60);
            change(control('zoom', 'One cycle takes'), 16);
            change(control('zoom', 'Spread across the fixtures'), 'row');""")
        self.assertEqual([{"function": "zoom", "shape": "triangle", "low": 0.4, "high": 0.6, "cyclesPerSecond": 0.1,
                           "beatsPerCycle": 16, "followsTempo": True, "spread": "row"}], scene["beams"])
        self.assertEqual({"gobo": "Stars", "goboRotation": 0.1}, {
            name: round(value, 2) if isinstance(value, float) else value
            for name, value in scene["targets"][0]["base"].items()})

    def test_gobos(self):
        scene = self.edit("""
            mode('gobo', 'Effect').click();
            setting('gobo').querySelector('[aria-label="Add a gobo"]').click();
            change(control('gobo', 'Gobo 1'), 'Rings');
            change(control('gobo', 'Order'), 'bounce');
            change(control('gobo', 'Next change after'), 2);""")
        effect = scene["beams"][0]
        self.assertEqual(["Rings", "Rings", "Spirals", "Open"], effect["gobos"])
        self.assertEqual(("gobo", "bounce", 2), (effect["function"], effect["order"], effect["beatsPerCycle"]))
        # Never fewer than two.
        scene = self.edit("""
            const remove = () => setting('gobo').querySelector('[aria-label="Remove the last gobo"]');
            while (!remove().disabled) remove().click();""")
        self.assertEqual(["Rings", "Rings"], scene["beams"][0]["gobos"])

    def test_back_to_a_fixed_value(self):
        scene = self.edit("mode('zoom', 'Effect').click(); mode('gobo', 'Effect').click();")
        self.assertEqual(["zoom", "gobo"], [effect["function"] for effect in scene["beams"]])
        scene = self.edit("""
            mode('zoom', 'Fixed').click();
            setting('gobo').querySelector('.quiet').click();""")
        self.assertEqual([], scene["beams"])
        self.assertEqual({"zoom", "goboRotation"}, set(scene["targets"][0]["base"]))

    def test_part_that_is_turned_off(self):
        """Its effects disappear from the scene."""
        scene = self.edit("mode('zoom', 'Effect').click(); element('Color').click(); element('Beam').click();")
        self.assertEqual((["color"], []), (scene["parts"], scene["beams"]))


class LightSearchTest(WebTest):
    page = "fixtures/new"
    HELPERS = HELPERS + """
        const items = () => [...document.querySelectorAll('#view .list a')];
        const link = (text) => [...document.querySelectorAll('#view a')].find((a) => a.textContent.includes(text));
        const type = (text) => {
          const input = document.querySelector('#view input[type=search]');
          input.value = text;
          input.dispatchEvent(new Event('input'));
        };
        const press = async (text) => (await until(() => link(text))).click();
        const save = async () => {
          (await until(() => element('Save')?.ariaDisabled === 'false' && element('Save'))).click();
          await until(() => location.hash === '#/fixtures' && link('New fixture'));
        };
    """

    def script(self, script, *arguments):
        return self.browser.run(self.HELPERS + script, *arguments)

    def search(self, *queries):
        """Returns the best lights for each query, and whether they only fit roughly."""
        return self.browser.run("""
            const { loadLights, searchLights } = await import('/js/light-library.js');
            const { t } = await import('/js/i18n.js');
            const lights = await loadLights();
            return args[0].map((query) => {
              const { hits, isFuzzy } = searchLights(lights, query, (kind) => t(`light.${kind}`));
              return [hits.map(({ maker, model }) => `${maker} ${model}`), isFuzzy];
            });""", queries)

    def test_all_modes(self):
        """The interface creates the same fixtures that test/library/run.py sends to Uniglow."""
        spec = importlib.util.spec_from_file_location("library_test", ROOT / "test/library/run.py")
        library_test = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(library_test)
        expected = []
        for _, _, _, modes in json.loads((ROOT / "library/fixtures.json").read_text()):
            for _, tokens, *extras in modes:
                fixture = library_test.to_fixture(tokens, *(extras or [{}]))
                del fixture["name"], fixture["address"]
                # The interface always names these values.
                expected.append({"dimmerOff": 0, "dimmerLow": 0, "dimmerHigh": 255, "panRange": 540, "tiltRange": 270,
                                 "beam": {}, "gobos": [], **fixture})
        actual = self.browser.run("""
            const { loadLights, toFixture } = await import('/js/light-library.js');
            return (await loadLights()).flatMap((light) => light.modes.map(toFixture));""")
        self.assertEqual(len(expected), len(actual))
        for one, other in zip(expected, actual):
            self.assertEqual(one, {name: value for name, value in other.items() if value is not None})

    def test_search(self):
        words, order, typo, swapped, alias, kind, nothing, signs = self.search(
            "stairville par 64", "64 PAR, Stairville", "stairvile par", "euroltie", "adj", "moving head", "qqqqq", "…")
        self.assertIn("Stairville LED PAR 64 Alu", words[0])
        self.assertEqual(sorted(words[0]), sorted(order[0]))
        self.assertTrue(typo[1] and swapped[1])
        self.assertTrue(all(name.startswith("Stairville") for name in typo[0]))
        self.assertTrue(swapped[0] and all(name.startswith("Eurolite") for name in swapped[0]))
        self.assertTrue(alias[0][0].startswith("American DJ"))
        self.assertGreater(len(kind[0]), 100)
        self.assertEqual([], nothing[0])
        self.assertEqual([], signs[0])

    def test_add(self):
        """From the search to the saved fixture, with the keyboard for the best light."""
        name, modes, shown = self.script("""
            type('intimidator spot duo 155');
            const name = items()[0].querySelector('strong').textContent;
            const key = new KeyboardEvent('keydown', { key: 'Enter' });
            document.querySelector('#view input').dispatchEvent(key);
            await until(() => document.querySelector('.mode-item'));
            const modes = items().map((item) => item.querySelector('b').textContent);
            items()[1].click();
            await until(() => document.querySelector('.on-light'));
            const shown = [...document.querySelectorAll('.on-light dd')].map((dd) => dd.textContent);
            await save();
            return [name, modes, shown];""")
        self.assertEqual("Intimidator Spot Duo 155", name)
        self.assertEqual(["10", "17", "20"], modes)
        fixture = next(entry for entry in self.api("GET", "/api/fixtures") if entry["name"] == name)
        self.assertEqual(["17 channels", str(fixture["address"])], shown)
        self.assertEqual(17, fixture["footprint"])
        stored = self.api("GET", f"/api/fixtures/{fixture['id']}")
        self.assertEqual(2, len(stored["sections"]))
        self.assertEqual(10, len(stored["gobos"]))

    def test_back(self):
        """Going back shows the same list with the same text."""
        text, hash_ = self.script("""
            await press('Chauvet');
            await until(() => document.querySelector('#view input')?.placeholder === 'Search in Chauvet');
            type('intimidator spot duo 155');
            items()[0].click();
            await until(() => document.querySelector('.mode-item'));
            document.querySelector('#view .back').click();
            const search = await until(() => document.querySelector('#view input[type=search]'));
            return [search.value, location.hash];""")
        self.assertEqual(("intimidator spot duo 155", "#/fixtures/new/maker/Chauvet"), (text, hash_))

    def test_copy(self):
        self.script("await press('Head 1'); await save();")
        fixtures = self.api("GET", "/api/fixtures")
        self.assertIn("Head 3", [fixture["name"] for fixture in fixtures])
        first, copied = (self.api("GET", f"/api/fixtures/{fixture['id']}") for fixture in fixtures
                         if fixture["name"] in ("Head 1", "Head 3"))
        for fixture in (first, copied):
            for name in ("id", "revision", "name", "address"):
                del fixture[name]
        self.assertEqual(first, copied)

    def test_other_ways(self):
        channels = self.script("""
            await press('General template');
            await press('Dimmer + RGB');
            await until(() => document.querySelector('.channels'));
            const count = document.querySelectorAll('.channels li').length;
            location.hash = '#/fixtures/new/custom';
            await until(() => document.querySelector('section.panel .channels'));
            return count;""")
        self.assertEqual(4, channels)

    def test_replace(self):
        """An existing fixture keeps its name, its address and the scenes that use it."""
        before = self.api("GET", "/api/fixtures/1")
        self.script("""
            location.hash = '#/fixtures/1';
            await press('Find the light');
            await until(() => document.querySelector('#view input[type=search]'));
            type('stairville led par 64 alu');
            items()[0].click();
            await until(() => document.querySelector('.on-light'));
            const name = document.querySelector('#view .panel input').value;
            if (name !== args[0]) throw name;
            if (element('Save').ariaDisabled === 'true') document.querySelector('#view .warnings button').click();
            await save();""", before["name"])
        after = self.api("GET", "/api/fixtures/1")
        self.assertEqual(before["name"], after["name"])
        self.assertEqual(5, after["footprint"])
        self.assertNotEqual(before["channels"], after["channels"])

    def test_unknown_address(self):
        """A broken or old link shows an error and no empty page."""
        for path in ("light/Nobody/Nothing", "light/Nobody/Nothing/0", "nothing", "%"):
            with self.subTest(path=path):
                self.assertTrue(self.script("""
                    location.hash = `#/fixtures/new/${args[0]}`;
                    await new Promise((resolve) => setTimeout(resolve, 500));
                    return Boolean(document.querySelector('#view').innerText.trim());""", path))


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of the Debian package. Uses only the Python standard library.

Needs the program of the environment linux_release. The tests that install the
package change the computer and are skipped, unless UNIGLOW_TEST_INSTALL is set.
Only use that on a machine that you can throw away, like in the CI. They need
systemd, sudo without a password, and must not run as root.
"""

import http.client
import json
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

sys.dont_write_bytecode = True
ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "test/integration"))
from pulse_server import PulseServer  # noqa: E402

SCRIPT = ROOT / "scripts/build_deb.py"
BINARY = ROOT / ".pio/build/linux_release/uniglow"
CONFIG = pathlib.Path("/etc/uniglow/uniglow.conf")
RULES = pathlib.Path("/usr/lib/udev/rules.d/60-uniglow-udmx.rules")
TIMEOUT = 20


def run(*command, check=True):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True)
    if check and result.returncode != 0:
        raise AssertionError(f"{command}: {result.stdout}{result.stderr}")
    return result


def build(directory, *version):
    return pathlib.Path(run(sys.executable, SCRIPT, BINARY, directory, *version).stdout.strip())


class PackageTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.root = pathlib.Path(directory.name)
        # Must not leak into the permissions of the package.
        umask = os.umask(0o077)
        try:
            cls.package = build(cls.root)
        finally:
            os.umask(umask)
        run("dpkg-deb", "--raw-extract", cls.package, cls.root / "content")
        cls.content = cls.root / "content"

    def test_control(self):
        version = json.loads((ROOT / "lib/core/library.json").read_text())["version"]
        fields = run("dpkg-deb", "--field", self.package).stdout
        self.assertIn(f"Version: {version}\n", fields)
        self.assertNotIn("@", fields.replace("@users.noreply.github.com", ""))
        architecture = run("dpkg-deb", "--field", self.package, "Architecture").stdout.strip()
        self.assertEqual(f"uniglow_{version}_{architecture}.deb", self.package.name)
        self.assertEqual("/etc/uniglow/uniglow.conf\n", (self.content / "DEBIAN/conffiles").read_text())

    def test_files_and_permissions(self):
        files = {}
        for line in run("dpkg-deb", "--contents", self.package).stdout.splitlines():
            mode, owner, _, _, _, name = line.split(maxsplit=5)
            self.assertEqual("root/root", owner, name)
            if mode.startswith("d"):
                self.assertEqual("drwxr-xr-x", mode, name)
            else:
                files[name] = mode
        self.assertEqual({
            "./etc/uniglow/uniglow.conf": "-rw-r--r--",
            "./usr/bin/uniglow": "-rwxr-xr-x",
            "./usr/lib/systemd/user/uniglow.service": "-rw-r--r--",
            "./usr/lib/udev/rules.d/60-uniglow-udmx.rules": "-rw-r--r--",
            "./usr/share/doc/uniglow/AUTHORS.library": "-rw-r--r--",
            "./usr/share/doc/uniglow/copyright": "-rw-r--r--",
        }, files)

    def test_scripts_are_valid(self):
        for name in ("postinst", "prerm", "postrm"):
            script = self.content / "DEBIAN" / name
            self.assertTrue(os.access(script, os.X_OK), name)
            run("sh", "-n", script)

    def start(self, config):
        """Returns the output of a start that ends early, because of its data directory."""
        return subprocess.run(
            [self.content / "usr/bin/uniglow", "--config", config, "--data", "/dev/null/data",
             "--port", "0", "--dmx", "simulated"],
            capture_output=True, text=True, timeout=TIMEOUT).stderr

    def test_configuration_is_valid(self):
        config = self.content / "etc/uniglow/uniglow.conf"
        self.assertIn("data directory", self.start(config))
        lines = config.read_text().splitlines()
        self.assertTrue(all(not line or line.startswith("#") for line in lines))
        # The suggested settings are valid as well.
        settings = [line[1:] for line in lines if line.startswith("#") and " = " in line]
        self.assertEqual(3, len(settings))
        suggested = self.root / "suggested.conf"
        suggested.write_text("\n".join(settings))
        self.assertIn("data directory", self.start(suggested))

    def test_rejects_other_programs_and_versions(self):
        for arguments in ((SCRIPT, self.root), (shutil.which("dpkg-deb"), self.root),
                          (BINARY, self.root, "1.2"), (BINARY, self.root, "1.2.3-1\nX: y")):
            result = run(sys.executable, SCRIPT, *arguments, check=False)
            self.assertEqual(1, result.returncode, arguments)
            self.assertIn("build_deb:", result.stderr)


@unittest.skipUnless("UNIGLOW_TEST_INSTALL" in os.environ, "changes the computer")
class InstallTest(unittest.TestCase):
    def setUp(self):
        self.assertNotEqual(0, os.getuid(), "must not run as root")
        self.assertIsNone(shutil.which("uniglow"), "Uniglow is installed already")
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        # Readable for the user "_apt".
        self.root = pathlib.Path(directory.name)
        self.root.chmod(0o755)
        self.runtime = pathlib.Path(f"/run/user/{os.getuid()}")
        os.environ["XDG_RUNTIME_DIR"] = str(self.runtime)
        run("sudo", "loginctl", "enable-linger", str(os.getuid()))
        self.wait_for(lambda: run("systemctl", "--user", "is-system-running", check=False)
                      .stdout.strip() in ("running", "degraded"))
        self.addCleanup(run, "sudo", "apt-get", "purge", "--yes", "uniglow", check=False)

    def wait_for(self, accept):
        end = time.monotonic() + TIMEOUT
        while time.monotonic() < end:
            try:
                if result := accept():
                    return result
            except OSError:
                pass
            time.sleep(0.1)
        log = run("journalctl", "--user", "--unit", "uniglow", "--no-pager", check=False)
        self.fail("timeout\n" + log.stdout + log.stderr)

    def request(self, method, path, body=None, port=8080):
        connection = http.client.HTTPConnection("127.0.0.1", port, timeout=TIMEOUT)
        try:
            connection.request(method, path, body and json.dumps(body),
                               {"Content-Type": "application/json"} if body else {})
            response = connection.getresponse()
            content = response.read()
            self.assertEqual(200, response.status, content)
            return json.loads(content)
        finally:
            connection.close()

    def install(self, package):
        run("sudo", "apt-get", "install", "--yes", package)

    def process(self):
        return int(run("systemctl", "--user", "show", "--property=MainPID", "--value", "uniglow")
                   .stdout)

    def is_active(self):
        return run("systemctl", "--user", "is-active", "uniglow", check=False).returncode == 0

    def test_life_of_an_installation(self):
        self.install(build(self.root))
        run("systemd-analyze", "--user", "verify", "/usr/lib/systemd/user/uniglow.service")
        self.assertTrue(RULES.is_file())
        self.assertFalse(self.is_active(), "must not start on its own")

        run("systemctl", "--user", "enable", "--now", "uniglow")
        self.wait_for(lambda: self.request("GET", "/api/state"))
        show = pathlib.Path.home() / ".local/share/uniglow"
        self.assertTrue(show.is_dir())

        # The service reaches the sound of the desktop.
        sound = self.runtime / "pulse/native"
        self.assertFalse(sound.exists(), "a sound service is running")
        sound.parent.mkdir(mode=0o700, exist_ok=True)
        server = PulseServer(sound)
        server.sources = {"out.monitor": ("Monitor of Speakers", 3, 1)}
        server.start()
        self.addCleanup(server.stop)
        self.wait_for(lambda: "out.monitor" in json.dumps(self.request("GET", "/api/audio/sources")))
        self.request("PUT", "/api/audio/source", {"id": "out.monitor"})
        self.wait_for(lambda: server.recorded == "out.monitor")

        # An update keeps the configuration and does not interrupt the lights.
        run("sudo", "sh", "-c", f"echo 'port = 8081' >> {CONFIG}")
        process = self.process()
        self.install(build(self.root, "999.0.0"))
        self.assertIn("port = 8081", CONFIG.read_text())
        self.assertEqual(process, self.process())
        self.request("GET", "/api/state")
        run("systemctl", "--user", "restart", "uniglow")
        self.wait_for(lambda: self.request("GET", "/api/state", port=8081))
        self.assertNotEqual(process, self.process())

        run("sudo", "apt-get", "remove", "--yes", "uniglow")
        self.wait_for(lambda: not self.is_active())
        self.assertFalse(RULES.exists())
        self.assertIn("port = 8081", CONFIG.read_text())

        run("sudo", "apt-get", "purge", "--yes", "uniglow")
        self.assertFalse(CONFIG.parent.exists())
        self.assertTrue(show.is_dir(), "the show belongs to the user")


if __name__ == "__main__":
    unittest.main(verbosity=2)

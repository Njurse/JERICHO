"""Tests for tools/jericho_setup/reqs.py -- requirements.txt install.

No test touches the network or this interpreter's real packages: _run,
module_available, pip_available, ensure_pip and install_requirements are
replaced with fakes. Stamp files go under a temporary JERICHO_REQS_CACHE.
"""

import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import jericho_setup.reqs as reqs  # noqa: E402


class Result:
    def __init__(self, returncode=0, stdout="", stderr=""):
        self.returncode = returncode
        self.stdout = stdout
        self.stderr = stderr


class Runner:
    def __init__(self, results=()):
        self.calls = []
        self.results = list(results)

    def __call__(self, command, **kwargs):
        self.calls.append(list(command))
        if not self.results:
            return Result()
        item = self.results.pop(0)
        if isinstance(item, BaseException):
            raise item
        return item


class ReqsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = self.tmp.name
        os.environ["JERICHO_REQS_CACHE"] = os.path.join(self.root, "cache")
        self.addCleanup(lambda: os.environ.pop("JERICHO_REQS_CACHE", None))
        self._restore = []

    def tearDown(self):
        for name, value in self._restore:
            setattr(reqs, name, value)

    def patch(self, name, value):
        self._restore.append((name, getattr(reqs, name)))
        setattr(reqs, name, value)

    def _req(self, rel, body):
        path = os.path.join(self.root, rel)
        parent = os.path.dirname(path)
        if parent:
            os.makedirs(parent, exist_ok=True)
        with open(path, "w", encoding="utf-8", newline="\n") as fh:
            fh.write(body)
        return path

    def test_packages_from_skips_comments_and_pins(self):
        path = self._req("requirements.txt", "# comment\n\nPillow>=9\nnumpy\n# pygame-ce\n")
        self.assertEqual(reqs.packages_from(path), ["Pillow", "numpy"])

    def test_import_name_for_pillow(self):
        self.assertEqual(reqs.import_name("Pillow"), "PIL")
        self.assertEqual(reqs.import_name("numpy"), "numpy")
        self.assertEqual(reqs.import_name("customtkinter"), "customtkinter")

    def test_requirement_files_finds_root_and_tools_car(self):
        self._req("requirements.txt", "customtkinter\nPillow\nnumpy\n")
        self._req(os.path.join("tools", "car", "requirements.txt"), "Pillow\nnumpy\n")
        self._req(os.path.join("JERICHO", "MODS", "bake", "tools", "car", "requirements.txt"), "Pillow\n")
        found = reqs.requirement_files(self.root)
        self.assertEqual(len(found), 3)
        norm = [p.replace("\\", "/") for p in found]
        self.assertTrue(norm[0].endswith("/requirements.txt") or norm[0].endswith("requirements.txt"))
        self.assertTrue(any(p.endswith("tools/car/requirements.txt") for p in norm))
        self.assertTrue(any(p.endswith("bake/tools/car/requirements.txt") for p in norm))

    def test_requirement_files_skips_missing(self):
        path = self._req("requirements.txt", "Pillow\n")
        found = reqs.requirement_files(self.root)
        self.assertEqual(found, [os.path.normpath(path)])

    def test_install_commands_use_user_then_plain_with_dash_r(self):
        self.patch("in_venv", lambda: False)
        commands = reqs.install_commands("requirements.txt")
        self.assertEqual(commands[0][-5:], [
            "install", "--user", "--disable-pip-version-check", "-r", "requirements.txt"])
        self.assertEqual(commands[1][-4:], [
            "install", "--disable-pip-version-check", "-r", "requirements.txt"])
        self.assertNotIn("--user", commands[1])

    def test_stamp_skips_pip_on_rerun(self):
        req = self._req("requirements.txt", "Pillow\n")
        reqs.write_stamp(req)

        def no_install(*args, **kwargs):
            raise AssertionError("stamp should skip pip")

        self.patch("install_requirements", no_install)
        self.assertTrue(reqs.ensure_file(req, install=True))

    def test_successful_install_writes_stamp(self):
        req = self._req("requirements.txt", "Pillow\n")
        self.patch("ensure_pip", lambda: True)
        self.patch("install_requirements", lambda path: True)
        self.assertTrue(reqs.ensure_file(req, install=True))
        self.assertTrue(reqs.stamp_matches(req))

    def test_offline_failure_is_ok_when_already_satisfied(self):
        req = self._req("requirements.txt", "Pillow\n")
        self.patch("ensure_pip", lambda: True)
        self.patch("install_requirements", lambda path: False)
        self.patch("all_importable", lambda packages: True)
        self.assertTrue(reqs.ensure_file(req, install=True))
        self.assertTrue(reqs.stamp_matches(req))

    def test_offline_failure_is_error_when_missing(self):
        req = self._req("requirements.txt", "Pillow\nnumpy\n")
        self.patch("ensure_pip", lambda: True)
        self.patch("install_requirements", lambda path: False)
        self.patch("all_importable", lambda packages: False)
        self.assertFalse(reqs.ensure_file(req, install=True))
        self.assertFalse(reqs.stamp_matches(req))

    def test_check_mode_does_not_install(self):
        req = self._req("requirements.txt", "Pillow\n")

        def no_install(*args, **kwargs):
            raise AssertionError("check mode must not install")

        self.patch("install_requirements", no_install)
        self.patch("ensure_pip", no_install)
        self.patch("all_importable", lambda packages: True)
        self.patch("module_available", lambda name: True)
        self.assertTrue(reqs.ensure_file(req, install=False))
        self.assertFalse(reqs.stamp_matches(req))

    def test_install_tries_user_before_plain(self):
        self.patch("in_venv", lambda: False)
        runner = Runner([Result(1), Result(0)])
        self.patch("_run", runner)
        self.assertTrue(reqs.install_requirements("requirements.txt"))
        installs = [c for c in runner.calls if "install" in c]
        self.assertEqual(len(installs), 2)
        self.assertIn("--user", installs[0])
        self.assertNotIn("--user", installs[1])
        self.assertIn("-r", installs[0])

    def test_venv_skips_user_install(self):
        self.patch("in_venv", lambda: True)
        commands = reqs.install_commands("requirements.txt")
        self.assertEqual(len(commands), 1)
        self.assertNotIn("--user", commands[0])
        self.assertIn("-r", commands[0])


if __name__ == "__main__":
    unittest.main()

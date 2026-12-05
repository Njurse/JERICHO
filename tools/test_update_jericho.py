#!/usr/bin/env python3
"""Tests for update_jericho --check (no network, no large downloads).

    python tools/test_update_jericho.py        (from the repo root)
"""
from __future__ import annotations

import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BAT = ROOT / "update_jericho.bat"
SH = ROOT / "update_jericho.sh"

DIGEST_WIN = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
DIGEST_LIN = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"


def _fixture(tag="v0.14.3", win_digest=DIGEST_WIN, lin_digest=DIGEST_LIN):
    return {
        "tag_name": tag,
        "assets": [
            {"name": "JERICHO_Release_win64.zip", "digest": f"sha256:{win_digest}"},
            {"name": "JERICHO_Release_dev_win64.zip", "digest": f"sha256:{win_digest}"},
            {"name": "JERICHO_Release_linux-x64.tar.gz", "digest": f"sha256:{lin_digest}"},
            {"name": "JERICHO_Release_dev_linux-x64.tar.gz", "digest": f"sha256:{lin_digest}"},
        ],
    }


def _is_windows():
    return os.name == "nt"


def _script():
    if _is_windows():
        return BAT
    return SH


class UpdateCheckTests(unittest.TestCase):
    def setUp(self):
        self.td = Path(tempfile.mkdtemp(prefix="jer-upd-test-"))
        self.install = self.td / "install"
        self.install.mkdir()
        (self.install / "JERICHO" / "CONFIG").mkdir(parents=True)
        script = _script()
        self.assertTrue(script.is_file(), f"missing {script}")
        dest = self.install / script.name
        shutil.copy2(script, dest)
        if not _is_windows():
            dest.chmod(dest.stat().st_mode | stat.S_IEXEC)
        self.fixture = self.td / "latest.json"

    def tearDown(self):
        shutil.rmtree(self.td, ignore_errors=True)

    def _write_json(self, data, path=None):
        path = path or (self.install / "JERICHO" / "CONFIG" / "installed.json")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(data, indent=2) + "\n", encoding="utf-8")
        return path

    def _write_fixture(self, **kwargs):
        self.fixture.write_text(json.dumps(_fixture(**kwargs), indent=2) + "\n", encoding="utf-8")

    def _check(self, *extra):
        env = os.environ.copy()
        env["JERICHO_UPDATE_JSON"] = str(self.fixture)
        env.pop("JERICHO_UPDATE_REPO", None)
        if _is_windows():
            cmd = ["cmd", "/c", str(self.install / "update_jericho.bat"), "--check", *extra]
        else:
            cmd = ["sh", str(self.install / "update_jericho.sh"), "--check", *extra]
        proc = subprocess.run(
            cmd,
            cwd=str(self.install),
            env=env,
            capture_output=True,
            text=True,
        )
        out = (proc.stdout or "") + (proc.stderr or "")
        return proc.returncode, out

    def test_missing_sha256_older_tag_prompts(self):
        """A fresh-style installed.json with a tag but no sha256 must still offer an update."""
        self._write_fixture(tag="v0.14.3")
        self._write_json({"tag": "v0.14.0", "asset": "JERICHO_Release_win64.zip"})
        code, out = self._check()
        self.assertNotIn("no installed.json sha256", out, out)
        self.assertIn("a newer JERICHO is available", out, out)
        self.assertEqual(code, 2, out)

    def test_missing_sha256_same_tag_is_current(self):
        self._write_fixture(tag="v0.14.3")
        self._write_json({"tag": "v0.14.3", "asset": "JERICHO_Release_win64.zip"})
        code, out = self._check()
        self.assertNotIn("no installed.json sha256", out, out)
        self.assertIn("this install is up to date", out, out)
        self.assertEqual(code, 0, out)

    def test_unknown_install_offers_update(self):
        """No installed.json and no exe version: offer the update instead of skipping."""
        self._write_fixture(tag="v0.14.3")
        inst = self.install / "JERICHO" / "CONFIG" / "installed.json"
        if inst.exists():
            inst.unlink()
        code, out = self._check()
        self.assertNotIn("no installed.json sha256", out, out)
        self.assertIn("no recorded version", out, out)
        self.assertEqual(code, 2, out)

    def test_sha256_match_is_current(self):
        digest = DIGEST_WIN if _is_windows() else DIGEST_LIN
        self._write_fixture(tag="v0.14.3")
        self._write_json({"tag": "v0.14.3", "asset": "JERICHO_Release_win64.zip", "sha256": digest})
        code, out = self._check()
        self.assertIn("this install is up to date", out, out)
        self.assertEqual(code, 0, out)

    def test_sha256_mismatch_same_tag_is_recut(self):
        self._write_fixture(tag="v0.14.3")
        self._write_json({
            "tag": "v0.14.3",
            "asset": "JERICHO_Release_win64.zip",
            "sha256": "ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff",
        })
        code, out = self._check()
        self.assertIn("was re-cut", out, out)
        self.assertEqual(code, 2, out)

    def test_exe_version_without_installed_json(self):
        """If JERICHO.exe is present, --check uses its FileVersion even with no json."""
        exe_src = Path(r"F:\Games\JERICHO Release\JERICHO.exe")
        if not exe_src.is_file():
            self.skipTest("no local JERICHO.exe to read a FileVersion from")
        shutil.copy2(exe_src, self.install / "JERICHO.exe")
        inst = self.install / "JERICHO" / "CONFIG" / "installed.json"
        if inst.exists():
            inst.unlink()
        self._write_fixture(tag="v0.14.3")
        code, out = self._check()
        self.assertNotIn("no installed.json sha256", out, out)
        self.assertIn("this install is up to date", out, out)
        self.assertIn("0.14.3", out, out)
        self.assertEqual(code, 0, out)

    def test_exe_version_older_than_latest_prompts(self):
        exe_src = Path(r"F:\Games\JERICHO Release\JERICHO.exe")
        if not exe_src.is_file():
            self.skipTest("no local JERICHO.exe to read a FileVersion from")
        shutil.copy2(exe_src, self.install / "JERICHO.exe")
        inst = self.install / "JERICHO" / "CONFIG" / "installed.json"
        if inst.exists():
            inst.unlink()
        self._write_fixture(tag="v0.14.9")
        code, out = self._check()
        self.assertNotIn("no installed.json sha256", out, out)
        self.assertIn("a newer JERICHO is available", out, out)
        self.assertIn("0.14.3", out, out)
        self.assertEqual(code, 2, out)


if __name__ == "__main__":
    # Also support a no-unittest argv so CI prints clearly.
    runner = unittest.TextTestRunner(verbosity=2)
    result = runner.run(unittest.defaultTestLoader.loadTestsFromModule(sys.modules[__name__]))
    sys.exit(0 if result.wasSuccessful() else 1)

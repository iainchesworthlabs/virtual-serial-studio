#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for sign_studio_plugins.sh, with a key that is made for the test.

    python3 -m unittest discover -s tools/ci -p "test_sign_studio_plugins.py" -v
"""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "sign_studio_plugins.sh"
SIGN_TOOL = HERE.parent / "plugin_sign.py"
PLUGIN = "studio-plugins/com.virtualserialstudio.boards"


@unittest.skipIf(sys.platform == "win32" or not shutil.which("openssl"), "needs a POSIX shell and OpenSSL")
class SignStudioPlugins(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        folder = self.root / "tree" / PLUGIN
        (folder / "bin").mkdir(parents=True)
        (folder / "plugin.json").write_text('{"id": "com.virtualserialstudio.boards", "version": "1.0.0"}\n', encoding="utf-8")
        program = folder / "bin" / "program"
        program.write_bytes(b"\x00program")
        program.chmod(0o755)
        (self.root / "in").mkdir()
        for name in ("linux", "windows"):
            with tarfile.open(self.root / "in" / f"{name}.tar", "w") as archive:
                archive.add(self.root / "tree" / "studio-plugins", "studio-plugins")
        self.key, self.public = self.make_key("plugins")

    def make_key(self, name: str) -> tuple[str, str]:
        file = self.root / f"{name}.test-key"
        made = subprocess.run([sys.executable, str(SIGN_TOOL), "keygen", "--out", str(file)],
                              capture_output=True, text=True, check=True)
        return file.read_text(encoding="utf-8"), made.stdout.split()[0]

    def run_script(self, key: str, public: str) -> subprocess.CompletedProcess[str]:
        keys = self.root / "keys.json"
        keys.write_text(json.dumps({"keys": [
            {"key_id": "other", "public_key": "0" * 64, "purpose": "plugin-revocations",
             "valid_to": "2029-01-01"},
            {"key_id": "test-key", "public_key": public, "purpose": "plugin", "valid_to": "2028-11-14"},
        ]}), encoding="utf-8")
        environment = {**os.environ, "PLUGIN_SIGNING_KEY": key.rstrip("\n"), "VSS_PLUGIN_KEY_LIST": str(keys)}
        environment.pop("PLUGIN_SIGNING_PASSPHRASE", None)
        return subprocess.run(["bash", str(SCRIPT), str(self.root / "in"), str(self.root / "out"), str(self.root)],
                              capture_output=True, text=True, env=environment, check=False)

    def test_each_archive_gets_a_signature_and_is_otherwise_the_same(self) -> None:
        result = self.run_script(self.key, self.public)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for name in ("linux", "windows"):
            with tarfile.open(self.root / "out" / f"{name}.tar") as archive:
                signature = json.load(archive.extractfile(f"{PLUGIN}/plugin.sig"))
                self.assertEqual(signature["key_id"], "test-key")
                self.assertEqual(archive.extractfile(f"{PLUGIN}/bin/program").read(), b"\x00program")
                self.assertTrue(archive.getmember(f"{PLUGIN}/bin/program").mode & 0o100)

    def test_the_signed_manifest_lists_the_files_and_has_the_last_day_of_the_key(self) -> None:
        result = self.run_script(self.key, self.public)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        with tarfile.open(self.root / "out" / "linux.tar") as archive:
            manifest = json.load(archive.extractfile(f"{PLUGIN}/plugin.json"))
        self.assertEqual(manifest["id"], "com.virtualserialstudio.boards")
        self.assertEqual(manifest["not_after"], "2028-11-14")
        digest = hashlib.sha512(b"\x00program").hexdigest()
        self.assertEqual(manifest["files"], [{"path": "bin/program", "size": 8, "sha512": digest}])

    def test_a_key_that_studio_does_not_trust_is_an_error(self) -> None:
        other, _ = self.make_key("other")
        self.assertNotEqual(self.run_script(other, self.public).returncode, 0)

    def test_the_key_does_not_stay_and_is_not_printed(self) -> None:
        result = self.run_script(self.key, self.public)
        self.assertFalse((self.root / "plugin-signing.key").exists())
        secret = self.key.splitlines()[1]
        self.assertNotIn(secret, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

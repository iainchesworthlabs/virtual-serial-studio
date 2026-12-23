#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/make_wheel.py.

python3 -m unittest discover -s tools -p "test_make_wheel.py" -v
"""

from __future__ import annotations

import base64
import csv
import hashlib
import io
import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make_wheel

SOURCE = Path(__file__).resolve().parent.parent / "adapters" / "python"


class MakeWheel(unittest.TestCase):
    def setUp(self) -> None:
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.out = Path(scratch.name)

    def test_the_wheel_holds_the_client_and_describes_it(self) -> None:
        wheel = make_wheel.make_wheel(SOURCE, "1.2.3", self.out)
        self.assertEqual(wheel.name, "vss_control-1.2.3-py3-none-any.whl")
        with zipfile.ZipFile(wheel) as archive:
            names = set(archive.namelist())
            wanted = {f"vss_control/{path.name}" for path in (SOURCE / "vss_control").glob("*.py")}
            info = "vss_control-1.2.3.dist-info"
            self.assertEqual(names, wanted | {f"{info}/METADATA", f"{info}/WHEEL", f"{info}/RECORD"})
            metadata = archive.read(f"{info}/METADATA").decode("utf-8")
            self.assertIn("\nName: vss-control\nVersion: 1.2.3\n", metadata)
            self.assertIn("\nRequires-Python: >=3.9\n", metadata)
            for name, digest, size in csv.reader(io.StringIO(archive.read(f"{info}/RECORD").decode("ascii"))):
                if name.endswith("/RECORD"):
                    self.assertEqual((digest, size), ("", ""))
                    continue
                data = archive.read(name)
                found = base64.urlsafe_b64encode(hashlib.sha256(data).digest()).rstrip(b"=").decode("ascii")
                self.assertEqual((digest, int(size)), (f"sha256={found}", len(data)))

    def test_the_client_can_be_imported_from_the_wheel(self) -> None:
        wheel = make_wheel.make_wheel(SOURCE, "1.2.3", self.out)
        environment = {**os.environ, "PYTHONPATH": str(wheel)}
        done = subprocess.run(
            [sys.executable, "-c", "import vss_control; print(vss_control.__file__)"],
            env=environment,
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn(wheel.name, done.stdout)

    def test_the_same_input_gives_the_same_bytes(self) -> None:
        first = make_wheel.make_wheel(SOURCE, "1.2.3", self.out / "a").read_bytes()
        second = make_wheel.make_wheel(SOURCE, "1.2.3", self.out / "b").read_bytes()
        self.assertEqual(first, second)

    def test_a_version_that_a_wheel_cannot_have_is_refused(self) -> None:
        for version in ("", "1.0.0-rc.1", "v1", "1 0"):
            with self.assertRaises(SystemExit):
                make_wheel.make_wheel(SOURCE, version, self.out)


if __name__ == "__main__":
    unittest.main()

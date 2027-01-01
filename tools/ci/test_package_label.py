#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for package_label.py."""

from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import package_label  # noqa: E402
from check_release_version import TAG  # noqa: E402


class Label(unittest.TestCase):
    def test_a_release_is_named_after_its_tag(self) -> None:
        self.assertEqual(package_label.label("7", "v1.0.0-rc.8", "1.0.0", "v1.0.0-rc.8"), "v1.0.0-rc.8")
        self.assertEqual(package_label.label("7", "v1.0.0", "1.0.0", "v1.0.0"), "v1.0.0")

    def test_a_test_build_names_the_candidate_it_comes_after_and_the_run(self) -> None:
        self.assertEqual(package_label.label("255", "", "1.0.0", "v1.0.0-rc.8"), "v1.0.0-rc.8.test.255")

    def test_a_test_build_is_never_named_as_a_final_release(self) -> None:
        for nearest in ("", "v1.0.0", "v0.9.0", "v0.9.0-rc.1", "v1.0.0.1-rc.1"):
            with self.subTest(nearest=nearest):
                self.assertEqual(package_label.label("255", "", "1.0.0", nearest), "v1.0.0-test.255")

    def test_every_label_is_a_tag_of_the_project_version(self) -> None:
        for nearest in ("", "v1.0.0", "v1.0.0-rc.8"):
            match = TAG.match(package_label.label("255", "", "1.0.0", nearest))
            self.assertIsNotNone(match)
            self.assertEqual(match.group(1), "1.0.0")


if __name__ == "__main__":
    unittest.main()

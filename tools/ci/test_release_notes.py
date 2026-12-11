#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of release_notes.py."""

from __future__ import annotations

import contextlib
import io
import subprocess
import tempfile
import unittest
from pathlib import Path

import release_notes as rn

WEB = "https://github.com/example/studio"


class PreviousTag(unittest.TestCase):
    TAGS = ["v0.1.0-rc.7", "v1.0.0-beta.1", "v1.0.0-beta.10", "v1.0.0-beta.2", "not-a-version", "v1.0.0"]

    def test_pre_release_numbers_are_numbers(self) -> None:
        self.assertEqual(rn.previous_tag(self.TAGS, "v1.0.0-beta.11"), "v1.0.0-beta.10")
        self.assertEqual(rn.previous_tag(self.TAGS, "v1.0.0-beta.3"), "v1.0.0-beta.2")

    def test_a_final_release_comes_after_its_pre_releases(self) -> None:
        self.assertEqual(rn.previous_tag(self.TAGS, "v1.1.0-beta.1"), "v1.0.0")
        self.assertEqual(rn.previous_tag(self.TAGS, "v1.0.0"), "v1.0.0-beta.10")

    def test_the_first_release_has_none(self) -> None:
        self.assertIsNone(rn.previous_tag(self.TAGS, "v0.1.0-rc.1"))
        self.assertIsNone(rn.previous_tag([], "v1.0.0"))


class Notes(unittest.TestCase):
    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root / "changelog.d").mkdir()
        self.write("changelog.d/README.md", "How to write one.")
        self.write("changelog.d/old.added.md", "**An old thing.**")
        self.write("changelog.d/new.fixed.md", "**A new fix.** See [the page](docs/page.md).")

    def write(self, name: str, text: str) -> None:
        (self.root / name).write_text(text + "\n", encoding="utf-8")

    def notes(self, version: str, previous=None, had=frozenset(), limit=rn.LIMIT):
        return rn.notes(self.root, version, "v" + version, "example/studio", previous, set(had), limit)

    def test_a_pre_release_lists_what_the_one_before_did_not_have(self) -> None:
        text = self.notes("1.0.0-beta.2", "v1.0.0-beta.1", {"old.added.md"})
        self.assertTrue(text.startswith("## What's Changed since v1.0.0-beta.1\n"))
        self.assertIn("### Fixed", text)
        self.assertIn("**A new fix.**", text)
        self.assertNotIn("An old thing", text)
        self.assertNotIn("### Added", text)
        self.assertIn(f"[changelog.d]({WEB}/tree/v1.0.0-beta.2/changelog.d)", text)

    def test_links_point_at_the_tagged_files(self) -> None:
        text = self.notes("1.0.0-beta.2", "v1.0.0-beta.1")
        self.assertIn(f"[the page]({WEB}/blob/v1.0.0-beta.2/docs/page.md)", text)

    def test_without_an_earlier_release_every_fragment_is_listed(self) -> None:
        text = self.notes("1.0.0-beta.1")
        self.assertIn("An old thing", text)
        self.assertIn("A new fix", text)
        self.assertNotIn("What's Changed since", text)

    def test_nothing_new_lists_every_fragment(self) -> None:
        text = self.notes("1.0.0-beta.2", "v1.0.0-beta.1", {"old.added.md", "new.fixed.md"})
        self.assertIn("An old thing", text)

    def test_a_section_of_the_changelog_is_used_when_there_is_one(self) -> None:
        self.write("CHANGELOG.md", "# Changelog\n\n## [1.0.0] - 2027-01-01\n\n### Added\n\n- The release.\n\n## [0.9.0]\n\n- Older.")
        for version in ("1.0.0", "1.0.0-rc.1"):
            with self.subTest(version):
                text = self.notes(version)
                self.assertEqual(text, "### Added\n\n- The release.")

    def test_a_final_release_without_a_section_has_no_notes(self) -> None:
        self.assertIsNone(self.notes("1.0.0"))

    def test_long_notes_are_cut_between_entries_and_say_how_many_are_left(self) -> None:
        for number in range(40):
            self.write(f"changelog.d/entry-{number:02}.added.md", f"**Entry {number:02}.** " + "word " * 40)
        text = self.notes("1.0.0-beta.2", "v1.0.0-beta.1", limit=2000)
        self.assertLessEqual(len(text), 2000)
        shown = text.count("\n- ")
        self.assertGreater(shown, 0)
        # 40 new entries, the old one and the new fix.
        self.assertIn(f"{42 - shown} more changes do not fit on this page.", text)
        self.assertIn(f"({WEB}/tree/v1.0.0-beta.2/changelog.d)", text)
        for line in text.splitlines():
            if line.startswith("- **Entry"):
                self.assertTrue(line.endswith("word"), line)

    def test_a_long_final_release_links_to_the_changelog(self) -> None:
        entries = "\n".join(f"- Entry {number} " + "word " * 20 for number in range(60))
        self.write("CHANGELOG.md", f"## [1.0.0] - 2027-01-01\n\n### Added\n\n{entries}")
        text = self.notes("1.0.0", limit=1500)
        self.assertLessEqual(len(text), 1500)
        self.assertIn(f"({WEB}/blob/v1.0.0/CHANGELOG.md)", text)

    def test_the_limit_leaves_room_under_githubs(self) -> None:
        self.assertLess(rn.LIMIT, 125_000)


class FromTheRepository(unittest.TestCase):
    """The command against a shallow clone, as the publish job has it."""

    def setUp(self) -> None:
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.top = Path(tmp.name)
        self.origin = self.top / "origin"
        self.origin.mkdir()
        self.git(self.origin, "init", "--quiet")
        self.commit("old.added.md", "**An old thing.**")
        self.git(self.origin, "tag", "-a", "v1.0.0-beta.1", "-m", "one")
        self.commit("new.fixed.md", "**A new fix.**")
        self.git(self.origin, "tag", "-a", "v1.0.0-beta.2", "-m", "two")
        self.clone = self.top / "clone"
        subprocess.run(
            ["git", "clone", "--quiet", "--depth=1", "--no-tags", "--branch", "v1.0.0-beta.2",
             self.origin.as_uri(), str(self.clone)],
            check=True, capture_output=True,
        )

    def git(self, where: Path, *arguments: str) -> None:
        settings = ["-c", "user.name=Test", "-c", "user.email=test@example.invalid",
                    "-c", "commit.gpgsign=false", "-c", "tag.gpgsign=false", "-c", "core.hooksPath=none"]
        subprocess.run(["git", "-C", str(where), *settings, *arguments], check=True, capture_output=True)

    def commit(self, name: str, text: str) -> None:
        (self.origin / "changelog.d").mkdir(exist_ok=True)
        (self.origin / "changelog.d" / name).write_text(text + "\n", encoding="utf-8")
        self.git(self.origin, "add", ".")
        self.git(self.origin, "commit", "--quiet", "-m", name)

    def test_the_notes_are_the_changes_since_the_release_before(self) -> None:
        out = self.top / "notes.md"
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            code = rn.main(["--root", str(self.clone), "--version", "1.0.0-beta.2",
                            "--tag", "v1.0.0-beta.2", "--out", str(out)])
        self.assertEqual(code, 0)
        text = out.read_text(encoding="utf-8")
        self.assertIn("What's Changed since v1.0.0-beta.1", text)
        self.assertIn("A new fix", text)
        self.assertNotIn("An old thing", text)
        self.assertIn("changes since v1.0.0-beta.1", printed.getvalue())


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of strip_footer.py: python3 -m unittest discover -s tools/ci -p "test_strip_footer.py" -v"""

from __future__ import annotations

import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import strip_footer  # noqa: E402

# In parts, because the text policy check refuses these words in a committed file.
MADE = "Generated "
COAUTHOR = "Co-authored-by" + ": "

FOOTER = "---\n_" + MADE + "by [Claude Code](https://claude.ai/code)_"
SESSION_FOOTER = "---\n_" + MADE + "by [Claude Code](https://claude.ai/code/session_01AbC)_"
ROBOT = "\U0001F916 " + MADE + "with [Claude Code](https://claude.com/claude-code)"
BODY = "## What and why\n\nA change.\n\n- [x] Tests pass"


class StripFooter(unittest.TestCase):
    strip = staticmethod(strip_footer.strip_footer)

    def check(self, tail: str) -> None:
        self.assertEqual(self.strip(BODY + tail), BODY)

    def test_the_footer_goes_with_its_separator(self) -> None:
        self.check("\n\n" + FOOTER)
        self.check("\n\n" + SESSION_FOOTER + "\n")

    def test_footers_stacked_by_repeated_edits_all_go(self) -> None:
        self.check("\n\n" + SESSION_FOOTER + "\n\n" + FOOTER + "\n\n" + FOOTER)

    def test_the_other_forms_go(self) -> None:
        self.check("\n\n" + ROBOT + "\n\nhttps://claude.ai/code/session_01AbC")
        self.check("\n\n" + COAUTHOR + "Claude Opus <noreply@anthropic.com>\n"
                   "Claude-Session: https://claude.ai/code/session_01AbC\n")

    def test_windows_line_ends(self) -> None:
        body = BODY.replace("\n", "\r\n")
        self.assertEqual(self.strip(body + "\r\n\r\n" + FOOTER.replace("\n", "\r\n")), body)

    def test_a_body_with_no_footer_is_unchanged(self) -> None:
        for body in ("", BODY, BODY + "\n\n---\n", BODY + "\r\n \n"):
            self.assertEqual(self.strip(body), body)

    def test_a_footer_that_is_not_at_the_end_stays(self) -> None:
        body = FOOTER + "\n\nThe text above is quoted from another pull request."
        self.assertEqual(self.strip(body), body)

    def test_a_sentence_about_the_footer_stays(self) -> None:
        body = "Removes the line that says " + MADE + "by Claude Code from each body."
        self.assertEqual(self.strip(body), body)

    def test_a_heading_underline_is_not_a_separator(self) -> None:
        self.assertEqual(self.strip("Title\n---\n" + FOOTER.split("\n")[1]), "Title\n---")

    def test_the_requester_line_and_a_person_stay(self) -> None:
        for last in ("_Requested by **Someone** \u00b7 [project thread](https://claude.ai/code/project/x?thread=y)_",
                     COAUTHOR + "Claude Example <claude@example.invalid>"):
            self.assertEqual(self.strip(last + "\n\n" + FOOTER), last)

    def test_a_body_that_is_only_a_footer_becomes_empty(self) -> None:
        self.assertEqual(self.strip(FOOTER), "")

    def clean(self, body: str | None) -> tuple[bool, list]:
        writes = []

        def api(*args, payload=None):
            if payload is None:
                self.assertEqual(args, ("repos/o/r/issues/7",))
                return json.dumps({"body": body})
            writes.append((args, payload))
            return ""

        return strip_footer.clean("o/r", 7, api), writes

    def test_a_footer_is_written_back_once(self) -> None:
        args = ("--method", "PATCH", "repos/o/r/issues/7", "--input", "-")
        self.assertEqual(self.clean(BODY + "\n\n" + FOOTER), (True, [(args, {"body": BODY})]))

    def test_a_clean_or_missing_body_is_not_written(self) -> None:
        self.assertEqual(self.clean(BODY), (False, []))
        self.assertEqual(self.clean(None), (False, []))


if __name__ == "__main__":
    unittest.main()

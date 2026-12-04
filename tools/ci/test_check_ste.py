#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of tools/ci/check_ste.py (found by `unittest discover -s tools/ci`, so the changelog job runs them)."""

import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_ste  # noqa: E402

WORDS_26 = " ".join(["Word"] + ["word"] * 25) + "."
WORDS_25 = " ".join(["Word"] + ["word"] * 24) + "."
WORDS_21 = " ".join(["Word"] + ["word"] * 20) + "."
WORDS_20 = " ".join(["Word"] + ["word"] * 19) + "."


class Writing(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        (self.root / "docs").mkdir()
        (self.root / "tools" / "docs").mkdir(parents=True)
        self.config: dict = {"exceptions": []}
        self.write_config()
        (self.root / check_ste.LAYOUT).write_text(
            json.dumps({"pages": [{"src": "index.md", "new": ""}, {"src": "hidden.md", "new": None}]}), encoding="utf-8"
        )
        self.page("index.md", "Make a port. Link it to another port.\n")
        self.page("hidden.md", "It's not published, so it could say anything.\n")

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def write_config(self) -> None:
        (self.root / check_ste.EXCEPTIONS).write_text(json.dumps(self.config), encoding="utf-8")

    def page(self, name: str, text: str) -> None:
        (self.root / "docs" / name).write_text(text, encoding="utf-8")

    def problems(self, text: str | None = None) -> str:
        if text is not None:
            self.page("index.md", text)
        return "\n".join(check_ste.check(self.root)[0])

    def exception(self, phrase: str, file: str = "docs/index.md") -> None:
        self.config["exceptions"] = [{"file": file, "phrase": phrase, "reason": "x"}]
        self.write_config()

    def test_a_plain_page_passes(self) -> None:
        self.assertEqual(check_ste.check(self.root), ([], []))

    def test_the_repository_passes(self) -> None:
        problems, unused = check_ste.check(check_ste.ROOT)
        self.assertEqual(problems, [])
        self.assertEqual(unused, [])

    def test_a_page_that_is_not_published_is_not_read(self) -> None:
        self.assertNotIn("hidden.md", self.problems())

    def test_sentence_length_is_25_words(self) -> None:
        self.assertEqual(self.problems(WORDS_25 + "\n"), "")
        self.assertIn("index.md:1: a sentence of 26 words", self.problems(WORDS_26 + "\n"))

    def test_a_step_is_20_words(self) -> None:
        self.assertEqual(self.problems("1. " + WORDS_20 + "\n"), "")
        self.assertIn("a step of 21 words", self.problems("1. " + WORDS_21 + "\n"))
        self.assertEqual(self.problems("- " + WORDS_21 + "\n"), "")

    def test_each_sentence_of_a_paragraph_counts_on_its_own(self) -> None:
        self.assertEqual(self.problems(WORDS_25 + " " + WORDS_25 + "\n"), "")

    def test_a_code_span_is_one_word(self) -> None:
        self.assertEqual(self.problems(" ".join(["`vss_cli control port create`"] * 25) + ".\n"), "")

    def test_a_paragraph_has_6_sentences(self) -> None:
        six = " ".join(["Make a port."] * 6)
        self.assertEqual(self.problems(six + "\n"), "")
        self.assertIn("a paragraph of 7 sentences", self.problems(six + " Link it.\n"))

    def test_a_list_is_not_a_paragraph(self) -> None:
        self.assertEqual(self.problems("\n".join(f"- Item {n}." for n in range(9)) + "\n"), "")

    def test_a_contraction_fails_and_a_possessive_does_not(self) -> None:
        self.assertIn("contraction", self.problems("It's a port.\n"))
        self.assertIn("contraction", self.problems("Don’t close the port.\n"))
        self.assertEqual(self.problems("Studio's ports are free.\n"), "")

    def test_the_progressive_and_the_perfect_tense_fail(self) -> None:
        self.assertIn("progressive tense 'is running'", self.problems("The engine is running.\n"))
        self.assertIn("perfect tense 'has been'", self.problems("The port has been closed.\n"))
        self.assertIn("perfect tense 'have decided'", self.problems("After you have decided, click.\n"))
        self.assertEqual(self.problems("The engine runs. A port has limited access. Nothing is something.\n"), "")

    def test_the_modals_fail(self) -> None:
        for word in ("would", "could", "might", "should", "shall", "may"):
            self.assertIn(f"'{word}'", self.problems(f"The port {word} close.\n"))
        self.assertEqual(self.problems("The port can close. A user must close it.\n"), "")

    def test_latin_abbreviations_fail(self) -> None:
        for text in ("Use a port, e.g. COM3.\n", "Use a port, i.e. COM3.\n", "Ports, etc.\n", "Open and/or close it.\n"):
            self.assertIn("write it out", self.problems(text))
        self.assertEqual(self.problems("Set the viaduct and the version.\n"), "")

    def test_an_unapproved_word_fails_with_the_word_to_use(self) -> None:
        self.assertIn("use 'make sure'", self.problems("Ensure that the port is open.\n"))
        self.assertIn("use 'start'", self.problems("Begin with one port.\n"))
        self.assertEqual(self.problems("Start with one port.\n"), "")

    def test_what_is_not_prose_is_not_read(self) -> None:
        text = (
            "---\ntitle: It's a page\n---\n"
            f"# Heading that could be {WORDS_26}\n\n"
            f"```\n{WORDS_26} it's would\n```\n\n"
            f"<!-- {WORDS_26} -->\n\n"
            f'<pre class="x"><code>{WORDS_26} would\n{WORDS_26} may</code></pre>\n\n'
            f"<h2>Heading {WORDS_26}</h2>\n\n"
            f"[a port](https://example.com/it's/{WORDS_26})\n"
        )
        self.assertEqual(self.problems(text), "")

    def test_html_text_and_alt_text_are_read(self) -> None:
        self.assertIn("contraction", self.problems("<ul><li>It's a port.</li></ul>\n"))
        self.assertIn("index.md:2: a sentence of 26 words", self.problems(f'<p>Short.</p>\n<p>{WORDS_26}</p>\n'))
        self.assertIn("contraction", self.problems('<img src="a.png" alt="It\'s a picture.">\n'))

    def test_a_table_cell_is_read_on_its_own(self) -> None:
        self.assertEqual(self.problems(f"| a | b |\n|---|---|\n| {WORDS_25} | {WORDS_25} |\n"), "")
        self.assertIn("a sentence of 26 words", self.problems(f"| a | b |\n|---|---|\n| x | {WORDS_26} |\n"))

    def test_an_exception_covers_a_word_rule_and_not_a_length(self) -> None:
        self.exception("Don't panic")
        self.assertEqual(self.problems("The message says Don't panic when it stops.\n"), "")
        self.assertIn("a sentence of 28 words", self.problems("Don't panic " + WORDS_26 + "\n"))

    def test_an_exception_is_for_one_file_and_matches_across_case_and_line_breaks(self) -> None:
        self.exception("Don't\npanic")
        self.assertEqual(self.problems("The message says dont't PANIC.\n".replace("dont't", "don't")), "")
        self.exception("Don't panic", file="docs/other.md")
        self.assertIn("contraction", self.problems("The message says don't panic.\n"))

    def test_an_exception_that_matches_nothing_fails(self) -> None:
        self.exception("a phrase that no page has")
        self.assertEqual(check_ste.check(self.root)[1], ["docs/index.md: 'a phrase that no page has'"])

    def test_only_limits_the_run_to_the_named_pages(self) -> None:
        self.page("index.md", WORDS_26 + "\n")
        self.page("other.md", "Make a port.\n")
        self.assertEqual(check_ste.check(self.root, ["other.md"]), ([], []))


if __name__ == "__main__":
    unittest.main()

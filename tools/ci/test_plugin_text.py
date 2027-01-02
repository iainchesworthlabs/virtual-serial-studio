# SPDX-License-Identifier: GPL-3.0-or-later
"""The text that the Boards plugin shows keeps to the rules of docs/writing-style.md that a script can test.

Run from the repository root:  python3 -m unittest discover -s tools/ci -p "test_*.py" -v

It reads the texts from the source, where a text with a value in it is several literals with an expression between them. The expression
counts as one word. check_ste.py has the rules, and docs/writing-style.md says what only a person can check.
"""

from __future__ import annotations

import json
import re
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import check_ste  # noqa: E402

ROOT = Path(__file__).resolve().parents[2]
SOURCES = [
    *sorted((ROOT / "plugins/boards").glob("*.cpp")),
    *(ROOT / "sdk/board-flasher" / name for name in ("beken.cpp", "board_flasher.cpp", "esp.cpp", "find_chip.cpp", "program_file.cpp")),
]
MANIFEST = ROOT / "plugins/boards/plugin.json.in"
GUIDE = ROOT / "plugins/boards/README.md"

# Words that the panel used for the same things, and the one word that it uses now.
ONE_WORD = {
    "choose": "select",
    "press": "click (in the panel) or push (on the board)",
    "whole": "full or all",
    "need": "necessary or must",
    "needs": "necessary or must",
    "wrong": "incorrect",
    "never": "does not",
    "take off": "remove or disconnect",
    "take the power off": "disconnect the power",
    "plug in": "connect",
    "unplugged": "disconnected",
    "put back": "restore",
}
ONE_WORD_RE = re.compile(r"\b(" + "|".join(ONE_WORD) + r")\b", re.IGNORECASE)

LITERAL = r'"(?:[^"\\\n]|\\.)*"'
# Literals that follow each other, or that one expression joins.
JOINED = re.compile(rf"{LITERAL}(?:(?:\s*\+[^;\"{{}}?]*?\+\s*|\s*){LITERAL})*")


def without_comments(source: str) -> str:
    return re.sub(rf"({LITERAL})|//[^\n]*", lambda match: match.group(1) or "", source)


def texts_of(source: str) -> list[str]:
    """The sentences and labels of a C++ file."""
    found = []
    for match in JOINED.finditer(without_comments(source)):
        text = re.sub(rf"({LITERAL})|(\+[^\"]*?\+)", lambda part: part.group(1) or '"X"', match.group(0))
        text = re.sub(r'"\s*"', "", text)[1:-1]
        text = text.replace('\\"', "'").replace("\\n", "\n")
        # An #include, a name of something in the protocol, bytes of a file.
        if "\\" in text or not re.search(r"[A-Za-z]{2,} [A-Za-z]{2,}", text):
            continue
        found.append(text)
    return found


def problems_in(text: str) -> list[str]:
    found = []
    for line in text.split("\n"):
        step = re.match(r"\s*\d+\. ", line) is not None
        for sentence in check_ste.sentences_of(re.sub(r"^\s*\d+\. ", "", line)):
            limit = check_ste.STEP_WORDS if step else check_ste.SENTENCE_WORDS
            count = check_ste.words_in(sentence)
            if count > limit:
                found.append(f"{count} words, the limit is {limit}: {sentence}")
            found += [f"{each}: {sentence}" for each in check_ste.word_problems(sentence)]
            found += [
                f"{each.group(0)!r}; use {ONE_WORD[each.group(0).lower()]}: {sentence}" for each in ONE_WORD_RE.finditer(sentence)
            ]
    return found


class TheReader(unittest.TestCase):
    def test_a_text_in_parts_is_read_as_one(self) -> None:
        source = 'say("The plugin wrote " + name(x) +\n  " to "\n "the board."); // "not this one"\n'
        self.assertEqual(texts_of(source), ["The plugin wrote X to the board."])

    def test_what_breaks_a_rule_is_found(self) -> None:
        self.assertEqual(len(problems_in("The chip can't be read.")), 1)
        self.assertEqual(len(problems_in("Choose a file.")), 1)
        self.assertEqual(len(problems_in("1. " + "word " * 21 + "end.")), 1)
        self.assertEqual(problems_in("Select a file."), [])


class ThePluginText(unittest.TestCase):
    def test_the_panel_and_its_errors(self) -> None:
        count = 0
        problems = []
        for path in SOURCES:
            texts = texts_of(path.read_text(encoding="utf-8"))
            count += len(texts)
            problems += [f"{path.name}: {each}" for text in texts for each in problems_in(text)]
        # So that a change of the source can't leave the test with nothing to read.
        self.assertGreater(count, 100)
        self.assertEqual(problems, [])

    def test_the_manifest(self) -> None:
        manifest = json.loads(MANIFEST.read_text(encoding="utf-8"))
        texts = [manifest["summary"], manifest["description"]]
        texts += [each["reason"] for each in manifest["permissions"]]
        texts += [each["description"]["en"] for each in manifest["contributes"]["panels"]]
        self.assertEqual([each for text in texts for each in problems_in(text)], [])

    def test_the_guide(self) -> None:
        problems = []
        for block in check_ste.blocks_of(GUIDE.read_text(encoding="utf-8")):
            text = ("1. " if block.kind == "step" else "") + block.text
            problems += [f"line {block.line}: {each}" for each in problems_in(text)]
        self.assertEqual(problems, [])


if __name__ == "__main__":
    unittest.main()

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fail when a published page breaks a rule of ASD-STE100 (Simplified Technical English) that a script can test.

    python3 tools/ci/check_ste.py [--root .] [--files PAGE ...]

The pages are the ones that tools/docs/site_layout.json publishes (the entries whose "new" is not null). --files limits the run to
the named pages of docs/, for a writer who is working on one page. docs/writing-style.md is the writer's guide: what the rules are,
how they apply here, and what a script cannot check.

The check reads the text of a page the way a person does. It leaves out the front matter, comments, headings, code (fenced and inline,
and an inline code span counts as one word) and the targets of links, and it reads the text inside HTML blocks and the alt text of
pictures. It tests these rules:

  - A sentence has at most 25 words, and at most 20 words in a step (an item of a numbered list). Sentence length has no exceptions.
  - A paragraph has at most 6 sentences. Paragraph length has no exceptions.
  - No contractions.
  - No progressive tense (is, are, was or were with a word that ends in -ing) and no perfect tense (has, have or had with a past participle).
  - No would, could, might, should, shall or may. Use must, can, will or an if clause.
  - No Latin abbreviations (e.g., i.e., etc., vs, via) and no "and/or".
  - None of a short list of words that STE does not approve, with the approved word to use (AVOID below).

The word rules (everything except the two length rules) have exceptions. An exception of tools/docs/ste_exceptions.json names one file and
the words around the word and says why the text has to stay: the name of a page, or a message that the program shows and the page quotes
exactly. A line of an exception that matches nothing fails the check, so the list stays what the pages need.

STE has a dictionary of approved words and meanings. It is a licensed document and is not in this repository, so the check does not
test words against it. It tests the word list above, and a person still reads the text for the rules of the specification that a script
cannot test (an article before each noun, the active voice in a step, one instruction in each sentence, one meaning for each word).

docs/ci.md, "The writing check", says where the check runs.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
LAYOUT = Path("tools/docs/site_layout.json")
EXCEPTIONS = Path("tools/docs/ste_exceptions.json")

SENTENCE_WORDS = 25
STEP_WORDS = 20
PARAGRAPH_SENTENCES = 6

# Word, and the approved wording to use.
AVOID = {
    "ensure": "make sure",
    "utilise": "use",
    "utilize": "use",
    "begin": "start",
    "commence": "start",
    "prior to": "before",
    "in order to": "to",
    "subsequently": "after that",
    "additionally": "also",
    "furthermore": "also",
    "moreover": "also",
    "whilst": "while",
    "amongst": "among",
    "numerous": "many",
    "sufficient": "enough",
    "obtain": "get",
}
MODALS = ("would", "could", "might", "should", "shall", "may")
BE = r"(?:is|are|was|were|be|been|being|am)"
# Words that end in -ing and are not a verb form.
NOT_PARTICIPLES = {
    "thing", "nothing", "something", "anything", "everything", "string", "king", "ring", "spring", "wing", "sing", "ping", "bing",
    "evening", "morning", "ceiling", "darling", "sibling", "viking",
}
IRREGULAR = (
    "been become begun broken brought built chosen come dealt done drawn driven eaten fallen felt found flown forgotten given gone "
    "gotten grown heard held hidden kept known laid led left lost made meant met paid read run said seen sent shown shut sold spent "
    "spoken stood stolen taken thought thrown told understood woken won worn written"
).split()
# Words that end in -ed after has, have or had and are a noun or an adjective, not a past participle.
NOT_PAST_PARTICIPLES = {
    "need", "speed", "feed", "seed", "deed", "bed", "red", "shed", "hundred", "indeed", "weed", "breed",
    "limited", "unlimited", "advanced", "detailed", "mixed",
}

CONTRACTION = re.compile(
    r"\b(?:\w+n't|\w+'(?:re|ve|ll|d|m)|(?:it|that|there|here|let|what|who|how|where|when|he|she)'s)\b", re.IGNORECASE
)
PROGRESSIVE = re.compile(rf"\b{BE}\s+(?:not\s+)?([a-z]+ing)\b", re.IGNORECASE)
PERFECT = re.compile(
    r"\b(?:has|have|had)\s+(?:not\s+|never\s+|already\s+|also\s+|just\s+|still\s+)?(" + "|".join(IRREGULAR) + r"|[a-z]+ed)\b",
    re.IGNORECASE,
)
MODAL = re.compile(r"\b(" + "|".join(MODALS) + r")\b", re.IGNORECASE)
LATIN = re.compile(r"(?<!\w)(e\.g\.|i\.e\.|etc\.?|and/or|vs\.?|via)(?!\w)", re.IGNORECASE)
AVOID_WORD = re.compile(r"\b(" + "|".join(re.escape(w) for w in AVOID) + r")\b", re.IGNORECASE)

BREAK = "\x00"
BLOCK_TAG = re.compile(
    r"</?(?:p|li|ul|ol|div|section|article|figure|figcaption|header|footer|nav|aside|main|br|hr|table|thead|tbody|tr|td|th|"
    r"dl|dt|dd|details|summary|blockquote|pre|form|label|button|select|option|input|textarea|picture|source)\b[^>]*>",
    re.IGNORECASE,
)
HEADING_TAG = re.compile(r"<h[1-6]\b[^>]*>.*?</h[1-6]>", re.IGNORECASE)
ALT = re.compile(r"""<img\b[^>]*?\balt\s*=\s*(?:"([^"]*)"|'([^']*)')[^>]*>""", re.IGNORECASE)
ANY_TAG = re.compile(r"<[^>]+>")
LIST_MARKER = re.compile(r"^(?:([-*+])|(\d+)[.)])\s+")


@dataclass
class Block:
    line: int
    kind: str  # para, item, step, cell
    text: str


def plain(text: str) -> str:
    """The words a reader sees, with an inline code span as the one word X."""
    text = re.sub(r"\{\{.*?\}\}", "X", text)
    text = re.sub(r"\{[:.#][^}]*\}", "", text)
    text = re.sub(r"`[^`]*`", "X", text)
    text = re.sub(r"!\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", text)
    text = re.sub(r"\[([^\]]*)\]\[[^\]]*\]", r"\1", text)
    text = re.sub(r"<(https?://[^>]*)>", "X", text)
    text = ANY_TAG.sub("", text)
    text = re.sub(r"(\*\*|__|\*|(?<!\w)_|_(?!\w))", "", text)
    text = text.replace("’", "'").replace("‘", "'")
    text = (
        text.replace("&amp;", "&").replace("&nbsp;", " ").replace("&lt;", "<").replace("&gt;", ">").replace("&middot;", "-")
    )
    return re.sub(r"\s+", " ", text).strip()


def blocks_of(text: str) -> list[Block]:
    """The prose of a page as blocks, each with the line it starts on."""
    lines = text.split("\n")
    start = 0
    if lines and lines[0].strip() == "---":
        for i in range(1, len(lines)):
            if lines[i].strip() == "---":
                start = i + 1
                break
    pieces: list[tuple[int, str, str]] = []  # (line, text, kind or "" or BREAK)
    fence = ""
    in_comment = False
    in_pre = False
    for number in range(start, len(lines)):
        raw = lines[number]
        line = raw.strip()
        if fence:
            if line.startswith(fence):
                fence = ""
            continue
        if line.startswith("```") or line.startswith("~~~"):
            fence = line[:3]
            pieces.append((number + 1, "", BREAK))
            continue
        if in_comment:
            if "-->" in raw:
                in_comment = False
                raw = raw.split("-->", 1)[1]
                line = raw.strip()
            else:
                continue
        while "<!--" in raw:
            before, rest = raw.split("<!--", 1)
            if "-->" in rest:
                raw = before + " " + rest.split("-->", 1)[1]
            else:
                raw = before
                in_comment = True
        # <pre> blocks are code, as a fenced block is.
        if in_pre:
            if "</pre>" not in raw:
                continue
            in_pre = False
            raw = raw.split("</pre>", 1)[1]
        raw = re.sub(r"<pre\b[^>]*>.*?</pre>", " ", raw, flags=re.IGNORECASE)
        if re.search(r"<pre\b", raw, re.IGNORECASE):
            raw = re.split(r"<pre\b", raw, maxsplit=1, flags=re.IGNORECASE)[0]
            in_pre = True
        line = raw.strip()
        if not line:
            pieces.append((number + 1, "", BREAK))
            continue
        if line.startswith("#") or line.startswith("!!!") or line.startswith("???") or re.match(r"^\[[^\]]+\]:\s", line):
            pieces.append((number + 1, "", BREAK))
            continue
        if re.match(r"^\|?\s*:?-{2,}:?\s*(\|\s*:?-{2,}:?\s*)*\|?$", line):
            continue
        if line.startswith("|"):
            for cell in line.strip("|").split("|"):
                pieces.append((number + 1, "", BREAK))
                pieces.append((number + 1, cell, "cell"))
            pieces.append((number + 1, "", BREAK))
            continue
        line = re.sub(r"^>\s?", "", line)
        kind = ""
        marker = LIST_MARKER.match(line)
        if marker:
            kind = "step" if marker.group(2) else "item"
            line = line[marker.end():]
            pieces.append((number + 1, "", BREAK))
        line = HEADING_TAG.sub(BREAK, line)
        alts = [a or b for a, b in ALT.findall(line)]
        line = ALT.sub(BREAK, line)
        line = BLOCK_TAG.sub(BREAK, line)
        parts = line.split(BREAK)
        for i, part in enumerate(parts):
            if i:
                pieces.append((number + 1, "", BREAK))
            pieces.append((number + 1, part, kind if i == 0 else ""))
        for alt in alts:
            pieces.append((number + 1, "", BREAK))
            pieces.append((number + 1, alt, "para"))
            pieces.append((number + 1, "", BREAK))
    blocks: list[Block] = []
    current: list[str] = []
    first = 0
    kind = "para"
    for number, part, piece_kind in pieces + [(0, "", BREAK)]:
        if piece_kind == BREAK:
            joined = plain(" ".join(current))
            if joined:
                blocks.append(Block(first, kind, joined))
            current, first, kind = [], 0, "para"
            continue
        if not part.strip():
            continue
        if not current:
            first = number
            kind = piece_kind or "para"
        current.append(part)
    return blocks


def sentences_of(text: str) -> list[str]:
    return [s for s in re.split(r"(?<=[.!?])\s+(?=[A-Z0-9\"'(\[])", text) if s.strip()]


def words_in(sentence: str) -> int:
    return sum(1 for token in sentence.split() if re.search(r"\w", token))


def load(root: Path) -> dict:
    return json.loads((root / EXCEPTIONS).read_text(encoding="utf-8"))


def published(root: Path) -> list[str]:
    layout = json.loads((root / LAYOUT).read_text(encoding="utf-8"))
    return [page["src"] for page in layout["pages"] if page.get("new") is not None]


def normalise(text: str) -> str:
    return re.sub(r"\s+", " ", text.replace("’", "'")).lower()


def word_problems(sentence: str) -> list[str]:
    found: list[str] = []
    for match in CONTRACTION.finditer(sentence):
        found.append(f"contraction {match.group(0)!r}; write the words out")
    for match in PROGRESSIVE.finditer(sentence):
        if match.group(1).lower() not in NOT_PARTICIPLES:
            found.append(f"progressive tense {match.group(0)!r}; use the simple present, past or future")
    for match in PERFECT.finditer(sentence):
        if match.group(1).lower() not in NOT_PAST_PARTICIPLES:
            found.append(f"perfect tense {match.group(0)!r}; use the simple past or the simple present")
    for match in MODAL.finditer(sentence):
        found.append(f"{match.group(0)!r}; use must, can, will or an if clause")
    for match in LATIN.finditer(sentence):
        found.append(f"{match.group(0)!r}; write it out (for example: 'for example', 'and so on', 'or', 'with', 'against')")
    for match in AVOID_WORD.finditer(sentence):
        found.append(f"{match.group(0)!r} is not an approved word; use {AVOID[match.group(0).lower()]!r}")
    return found


def check(root: Path, only: list[str] | None = None) -> tuple[list[str], list[str]]:
    """(problems, exceptions that matched nothing)"""
    exceptions = load(root)["exceptions"]
    used: set[int] = set()
    problems: list[str] = []
    pages = only if only else published(root)
    for page in pages:
        path = root / "docs" / page
        for block in blocks_of(path.read_text(encoding="utf-8")):
            sentences = sentences_of(block.text)
            if block.kind == "para" and len(sentences) > PARAGRAPH_SENTENCES:
                problems.append(
                    f"docs/{page}:{block.line}: a paragraph of {len(sentences)} sentences; the limit is {PARAGRAPH_SENTENCES}. Split it"
                    f" or make a list"
                )
            limit = STEP_WORDS if block.kind == "step" else SENTENCE_WORDS
            for sentence in sentences:
                count = words_in(sentence)
                if count > limit:
                    where = "a step" if block.kind == "step" else "a sentence"
                    problems.append(f"docs/{page}:{block.line}: {where} of {count} words; the limit is {limit}: {sentence[:90]}...")
                text = normalise(sentence)
                for index, entry in enumerate(exceptions):
                    if entry["file"] == f"docs/{page}":
                        phrase = normalise(entry["phrase"])
                        if phrase in text:
                            text = text.replace(phrase, " " * len(phrase))
                            used.add(index)
                for problem in word_problems(text):
                    problems.append(f"docs/{page}:{block.line}: {problem}: {sentence[:90]}")
    unused = [] if only else [f"{e['file']}: {e['phrase']!r}" for i, e in enumerate(exceptions) if i not in used]
    return problems, unused


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--files", nargs="+", metavar="PAGE", help="pages of docs/ to check, for example user-guide/index.md")
    args = parser.parse_args(argv)
    # A page quotes characters (curly quotes, dashes) that a Windows console cannot encode.
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
    try:
        problems, unused = check(args.root, args.files)
    except (OSError, ValueError, KeyError) as error:
        print(f"check_ste: cannot check: {error}", file=sys.stderr)
        return 2
    for problem in problems:
        print(f"::error::{problem}")
    for entry in unused:
        print(f"::error::the exception for {entry} matches nothing: remove it, so the list stays what the pages need")
    if problems or unused:
        return 1
    print("Writing: every published page keeps to the rules of docs/writing-style.md that a script can test")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write the notes of a release, short enough for GitHub.

    release_notes.py --version 1.0.0-beta.5 --tag v1.0.0-beta.5 --out notes.md

A release with a section for its version in CHANGELOG.md (a final release) gets
that section. A pre-release without one gets the fragments of changelog.d that
the release before it did not have, so each page says what is new. The earlier
fragments stay in changelog.d for the final release.

GitHub takes at most 125,000 characters in a release page. Notes that are longer
are cut between two entries, with a line that links to the whole list.

Standard library and git only. Exit 1 when there are no notes to write.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
from pathlib import Path
from typing import List, Optional, Set, Tuple

REPOSITORY = "iainchesworthlabs/virtual-serial-studio"
# GitHub's limit is 125,000. The rest is for what is added by hand afterwards:
# the summary, the install table and the closing note (docs/releasing.md).
LIMIT = 115_000

ORDER = ["added", "changed", "deprecated", "removed", "fixed", "security"]
FRAGMENT = re.compile(r"^.+\.(?P<type>" + "|".join(ORDER) + r")\.md$")
TAG = re.compile(r"^v(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?$")
LINK = re.compile(r"(\]\()(?P<target>[^()\s]+)(?P<rest>[^()]*\))")


def precedence(tag: str) -> Optional[Tuple]:
    """A key that orders version tags as semantic versioning does."""
    match = TAG.match(tag)
    if match is None:
        return None
    numbers = (int(match.group(1)), int(match.group(2)), int(match.group(3)))
    suffix = match.group(4)
    if suffix is None:
        # A final release comes after all of its pre-releases.
        return (numbers, 1, ())
    parts = tuple((0, int(part), "") if part.isdigit() else (1, 0, part) for part in suffix.split("."))
    return (numbers, 0, parts)


def previous_tag(tags: List[str], tag: str) -> Optional[str]:
    """The newest of `tags` that is older than `tag`."""
    current = precedence(tag)
    if current is None:
        return None
    older = [(key, name) for name in tags if (key := precedence(name)) is not None and key < current]
    return max(older)[1] if older else None


def git(root: Path, *arguments: str) -> str:
    done = subprocess.run(["git", "-C", str(root), *arguments], capture_output=True, text=True, encoding="utf-8", check=True)
    return done.stdout


def earlier_release(root: Path, tag: str) -> Tuple[Optional[str], Set[str]]:
    """The release before `tag` and the names of the fragments it had. A shallow
    checkout is enough: only that one commit is fetched."""
    names = [line.split("refs/tags/", 1)[1] for line in git(root, "ls-remote", "--tags", "--refs", "origin").splitlines()]
    previous = previous_tag(names, tag)
    if previous is None:
        return None, set()
    git(root, "fetch", "--quiet", "--no-tags", "--depth=1", "origin", f"refs/tags/{previous}")
    listed = git(root, "ls-tree", "--name-only", "FETCH_HEAD", "changelog.d/")
    return previous, {line.rsplit("/", 1)[-1] for line in listed.splitlines()}


def changelog_section(root: Path, version: str) -> Optional[str]:
    """The body of the section of `version` in CHANGELOG.md."""
    path = root / "CHANGELOG.md"
    if not path.is_file():
        return None
    pattern = rf"^## \[{re.escape(version)}\][^\n]*\n(?P<body>.*?)(?=^## |\Z)"
    match = re.search(pattern, path.read_text(encoding="utf-8"), re.MULTILINE | re.DOTALL)
    body = match.group("body").strip() if match else ""
    return body or None


def fragments(root: Path, leave_out: Set[str]) -> str:
    """The waiting fragments, grouped by kind, without those in `leave_out`."""
    groups: dict = {kind: [] for kind in ORDER}
    for path in sorted((root / "changelog.d").glob("*.md")):
        match = FRAGMENT.match(path.name)
        if match and path.name not in leave_out:
            groups[match.group("type")].append(path.read_text(encoding="utf-8").strip())
    out = []
    for kind in ORDER:
        if groups[kind]:
            out.append(f"### {kind.capitalize()}\n")
            out.extend(f"- {entry}\n" for entry in groups[kind])
    return "\n".join(out).strip()


def absolute_links(text: str, base: str) -> str:
    """A release page cannot follow a path in the repository."""

    def replace(match: re.Match) -> str:
        target = match.group("target")
        if re.match(r"[a-z][a-z0-9+.-]*:|#|/", target, re.IGNORECASE):
            return match.group(0)
        return f"{match.group(1)}{base}{target}{match.group('rest')}"

    return LINK.sub(replace, text)


def fit(body: str, footer: str, full_list: str, limit: int) -> str:
    """`body` and `footer` in at most `limit` characters, cut between entries."""
    whole = f"{body}\n\n{footer}".strip() if footer else body
    if len(whole) <= limit:
        return whole
    blocks = re.split(r"(?m)^(?=- |### )", body)
    total = sum(block.startswith("- ") for block in blocks)

    def note(left_out: int) -> str:
        return f"{left_out} more changes do not fit on this page. [The whole list]({full_list}) has every one."

    kept: List[str] = []
    room = limit - len(note(total)) - 2
    used = 0
    for block in blocks:
        if used + len(block) > room:
            break
        kept.append(block)
        used += len(block)
    # A heading with nothing under it says nothing.
    while kept and kept[-1].startswith("### "):
        kept.pop()
    shown = sum(block.startswith("- ") for block in kept)
    return f"{''.join(kept).rstrip()}\n\n{note(total - shown)}".strip()


def notes(root: Path, version: str, tag: str, repository: str, previous: Optional[str], had: Set[str],
          limit: int = LIMIT) -> Optional[str]:
    """The notes, or None when there is nothing to say."""
    base = version.split("-", 1)[0]
    web = f"https://github.com/{repository}"
    section = changelog_section(root, base)
    if section is not None:
        full_list = f"{web}/blob/{tag}/CHANGELOG.md"
        return fit(absolute_links(section, f"{web}/blob/{tag}/"), "", full_list, limit)
    if "-" not in version:
        return None
    full_list = f"{web}/tree/{tag}/changelog.d"
    new = fragments(root, had) if previous else ""
    if new:
        body = f"## What's Changed since {previous}\n\n{new}"
        footer = f"Every change since the last full release is in [changelog.d]({full_list})."
    else:
        body = fragments(root, set())
        footer = ""
    if not body:
        return None
    return fit(absolute_links(body, f"{web}/blob/{tag}/"), footer, full_list, limit)


def main(argv: Optional[List[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--version", required=True, help="without the leading v")
    parser.add_argument("--tag", required=True)
    parser.add_argument("--out", required=True, help="the file to write")
    parser.add_argument("--root", default=".", help="the repository (default: .)")
    parser.add_argument("--repository", default=os.environ.get("GITHUB_REPOSITORY") or REPOSITORY)
    args = parser.parse_args(argv)
    root = Path(args.root)

    previous, had = None, set()
    if "-" in args.version:
        try:
            previous, had = earlier_release(root, args.tag)
        except (OSError, subprocess.CalledProcessError) as error:
            # The notes then list every waiting change, cut to fit.
            print(f"::warning::the release before {args.tag} could not be read: {error}", file=sys.stderr)

    text = notes(root, args.version, args.tag, args.repository, previous, had)
    if text is None:
        print(f"::error::{args.version} has no release notes: CHANGELOG.md has no section for it"
              " and changelog.d gives nothing", file=sys.stderr)
        return 1
    Path(args.out).write_text(text + "\n", encoding="utf-8", newline="\n")
    print(f"release_notes: {len(text)} characters" + (f", changes since {previous}" if previous else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())

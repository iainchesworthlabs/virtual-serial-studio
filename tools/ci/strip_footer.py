#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Remove the tool footer from the end of a pull request or issue body.

    python3 tools/ci/strip_footer.py --repo owner/name --number 12    # clean that pull request or issue, with gh
    python3 tools/ci/strip_footer.py < body.md > stripped.md          # a filter, to try it

A cloud session adds a footer that names the tool to each body it writes, and adds it again on each edit from the
session. The workflow strip-footer.yml runs this script on GitHub, where nothing adds the footer back.

Only the end of the body changes. The script removes these lines, repeated or mixed, with the blank lines around them
and the `---` separator above them:

  * the "Generated" line that names Claude Code, with or without a link, emphasis or the robot emoji;
  * a line that holds only a session link, with or without its `Claude-Session:` key;
  * a `Co-authored-by` line with the address of the tool.

A body that does not end with one of them comes out unchanged, byte for byte.
"""

from __future__ import annotations

import argparse
import json
import re
import subprocess
import sys

SESSION = r"https://claude\.ai/code/session_[\w-]+"
FOOTER = re.compile(
    r"\s*(?:"
    r"[^A-Za-z]*Generated (?:by|with) (?:\[Claude Code\]\([^)]*\)|Claude Code)[\s_*.]*"
    r"|(?:Claude-Session:\s*)?" + SESSION +
    r"|Co-authored-by[:][^<]*<noreply@anthropic\.com>\s*"
    r")\s*",
    re.IGNORECASE,
)


def strip_footer(body: str) -> str:
    lines = body.splitlines(keepends=True)
    end = len(lines)
    found = False
    while True:
        last = end
        while last > 0 and not lines[last - 1].strip():
            last -= 1
        if last > 0 and FOOTER.fullmatch(lines[last - 1]):
            end = last - 1
            found = True
            continue
        # A `---` straight under a line of text makes that line a heading, so it is not a separator.
        if found and last > 0 and lines[last - 1].strip() == "---" and (last == 1 or not lines[last - 2].strip()):
            end = last - 1
            continue
        break
    if not found:
        return body
    return "".join(lines[:last]).rstrip()


def gh_api(*args: str, payload: dict | None = None) -> str:
    text = None if payload is None else json.dumps(payload)
    return subprocess.run(["gh", "api", *args], input=text, stdout=subprocess.PIPE, encoding="utf-8", check=True).stdout


def clean(repo: str, number: int, api=gh_api) -> bool:
    """Read the body as it is now and write it back only when a footer came off. GitHub serves a pull request as an
    issue too, so one address does for both."""
    address = f"repos/{repo}/issues/{number}"
    body = json.loads(api(address))["body"] or ""
    stripped = strip_footer(body)
    if stripped == body:
        return False
    api("--method", "PATCH", address, "--input", "-", payload={"body": stripped})
    return True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--repo", help="owner/name")
    parser.add_argument("--number", type=int, help="number of the pull request or issue")
    args = parser.parse_args()
    if (args.repo is None) != (args.number is None):
        parser.error("--repo and --number go together")
    if args.repo:
        print("footer removed" if clean(args.repo, args.number) else "no footer to remove")
    else:
        body = sys.stdin.buffer.read().decode("utf-8")
        sys.stdout.buffer.write(strip_footer(body).encode("utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())

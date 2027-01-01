#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Print the version label that names the packages of a run of release.yml.

    python3 tools/ci/package_label.py <run number> [<tag>]

A release is named after its tag. A run without a tag makes test builds, and their label is
the release they come after and the number of the run, such as v1.0.0-rc.8.test.255, so that
two test builds, or a test build and a release, never have the same file name. When the
project version has no release candidate yet, or is already released, the label is
v<project version>-test.<run number>. Either way it is a tag of the project version with a
suffix, so the deb, the rpm and the Windows installer take their versions from it as they
do from a tag.
"""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from check_release_version import ROOT, declared_versions  # noqa: E402


def label(run_number: str, tag: str, project_version: str, nearest_tag: str) -> str:
    """The label; `nearest_tag` is the last tag before the commit, empty when there is none."""
    if tag:
        return tag
    if nearest_tag.startswith(f"v{project_version}-"):
        return f"{nearest_tag}.test.{run_number}"
    return f"v{project_version}-test.{run_number}"


def nearest_tag(root: Path = ROOT) -> str:
    found = subprocess.run(
        ["git", "-C", str(root), "describe", "--tags", "--match", "v*", "--abbrev=0", "HEAD"],
        capture_output=True, text=True, check=False)
    return found.stdout.strip() if found.returncode == 0 else ""


def main(argv: list[str]) -> int:
    if len(argv) not in (2, 3) or not argv[1].isdigit():
        print("usage: package_label.py <run number> [<tag>]", file=sys.stderr)
        return 2
    version = declared_versions()["CMakeLists.txt project(VERSION)"]
    print(label(argv[1], argv[2] if len(argv) == 3 else "", version, nearest_tag()))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

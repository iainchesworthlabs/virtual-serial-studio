#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of the wiring of the site publication: tools/docs/site_paths.json, publish-site.yml, docs.yml and release.yml.

    python -m unittest discover -s tools/ci -p "test_publish_site.py" -v

The work itself (plan, build, guard and the move of a release) is in icl-common-infra and tested there. What breaks here is
the glue: the `paths:` of the push trigger drifting from the list, a site file the list does not cover, the guard not being
waited for, or the release not moving `site`. The tests read the files as text, so they need no YAML library and no network.
"""

from __future__ import annotations

import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = ROOT / ".github" / "workflows"
PATHS = json.loads((ROOT / "tools" / "docs" / "site_paths.json").read_text(encoding="utf-8"))["paths"]
SHARED = r"uses: iainchesworthlabs/icl-common-infra/\.github/workflows/{}\.yml@([0-9a-f]{{40}}) # v\d+\.\d+\.\d+$"


def matches(path: str, patterns: list[str]) -> bool:
    """The matching of the shared publish_site.py: `*` stays within one folder name and `**` crosses folders."""
    for pattern in patterns:
        parts = re.split(r"(\*\*/|\*\*|\*)", pattern)
        wildcards = {"**/": "(?:.*/)?", "**": ".*", "*": "[^/]*"}
        if re.fullmatch("".join(wildcards.get(part, re.escape(part)) for part in parts), path):
            return True
    return False


def read(name: str) -> str:
    return (WORKFLOWS / name).read_text(encoding="utf-8")


def job(text: str, name: str) -> str:
    """The text of the job `name`, up to the next job."""
    match = re.search(rf"(?ms)^  {re.escape(name)}:\n(.*?)(?=^  [A-Za-z0-9_-]+:\n|\Z)", text)
    if match is None:
        raise AssertionError(f"no job {name}")
    return match.group(1)


def push_paths(text: str) -> list[str]:
    """The items of the `paths:` list of the push trigger."""
    match = re.search(r"(?m)^  push:\n    branches: \[develop\]\n    paths:\n((?:      - .*\n)+)", text)
    if match is None:
        raise AssertionError("no push trigger with paths")
    return [line.strip()[2:].strip("\"'") for line in match.group(1).splitlines()]


class SitePaths(unittest.TestCase):
    def test_the_list_is_well_formed(self) -> None:
        self.assertTrue(PATHS)
        self.assertEqual(len(PATHS), len(set(PATHS)))
        for pattern in PATHS:
            self.assertFalse(pattern.startswith("/"), pattern)
            self.assertNotIn("\\", pattern)

    def test_the_push_trigger_of_publish_site_is_the_list(self) -> None:
        self.assertEqual(push_paths(read("publish-site.yml")), PATHS)

    def test_the_site_files_are_site_paths(self) -> None:
        for path in (
            "docs/index.md",
            "docs/assets/guide.css",
            "mkdocs.yml",
            "requirements/docs.in",
            "requirements/docs.txt",
            "tools/docs/site_paths.json",
            ".github/actions/docs-site/action.yml",
            "tools/ci/site_tools.py",
            "tools/ci/check_site_pages.py",
            "tools/ci/check_release_data.py",
            "tools/ci/check_claims.py",
            "tools/ci/check_ste.py",
            "tools/ci/test_check_claims.py",
            "tools/ci/test_check_ste.py",
            "tools/ci/test_site_checks.py",
            "tools/ci/test_publish_site.py",
        ):
            with self.subTest(path=path):
                self.assertTrue(matches(path, PATHS))

    def test_the_application_and_its_build_are_not_site_paths(self) -> None:
        for path in (
            "CHANGELOG.md",
            "README.md",
            "CMakeLists.txt",
            "libs/vss_core/x.cpp",
            "apps/vss_gui/main.cpp",
            ".github/workflows/docs.yml",
            ".github/workflows/publish-site.yml",
            "tools/ci/precheck.py",
            "tools/ci/plan_legs.py",
            "tools/check_docs.py",
            "docs-site/x",
            "changelog.d/a.fixed.md",
        ):
            with self.subTest(path=path):
                self.assertFalse(matches(path, PATHS))

    def test_every_file_of_tools_docs_is_a_site_path(self) -> None:
        # tools/docs/ is listed by kind of file, so a new kind has to be added to the list.
        for path in sorted((ROOT / "tools" / "docs").rglob("*")):
            if path.is_file() and "__pycache__" not in path.parts:
                name = path.relative_to(ROOT).as_posix()
                with self.subTest(path=name):
                    self.assertTrue(matches(name, PATHS), f"{name} is not in tools/docs/site_paths.json")

    def test_the_old_script_is_left_on_site_for_the_workflow_of_the_last_release(self) -> None:
        # A publish deletes a site file that develop no longer has. The Docs workflow on `site` is the one of the last
        # release, and the one of v1.0.0-beta.1 runs this file.
        self.assertFalse(matches("tools/docs/publish_site.py", PATHS))

    def test_the_plan_counts_these_files_as_documentation(self) -> None:
        plan = json.loads((ROOT / ".github" / "ci" / "plan.json").read_text(encoding="utf-8"))
        for path in ("tools/docs/site_paths.json", "tools/ci/test_publish_site.py"):
            with self.subTest(path=path):
                self.assertTrue(matches(path, plan["docs"]))


class PublishSite(unittest.TestCase):
    def setUp(self) -> None:
        self.text = read("publish-site.yml")

    def test_it_runs_on_develop_and_by_hand_never_on_a_pull_request(self) -> None:
        self.assertRegex(self.text, r"(?m)^  push:\n    branches: \[develop\]\n")
        self.assertRegex(self.text, r"(?m)^  workflow_dispatch:")
        triggers = self.text.split("\njobs:")[0].split("\non:")[1]
        self.assertNotIn("pull_request", re.sub(r"(?m)^\s*#.*$", "", triggers))

    def test_publishes_go_one_at_a_time_and_a_waiting_one_is_kept(self) -> None:
        self.assertRegex(self.text, r"(?m)^concurrency:\n  group: publish-site\n  cancel-in-progress: false$")

    def test_it_calls_the_shared_workflow_and_passes_the_bot_secrets(self) -> None:
        body = job(self.text, "publish")
        self.assertRegex(body, "(?m)" + SHARED.format("publish-site"))
        self.assertIn("RELEASE_BOT_APP_ID: ${{ secrets.RELEASE_BOT_APP_ID }}", body)
        self.assertIn("RELEASE_BOT_PRIVATE_KEY: ${{ secrets.RELEASE_BOT_PRIVATE_KEY }}", body)
        self.assertRegex(self.text, r"(?m)^permissions: \{\}$")


class Guard(unittest.TestCase):
    def setUp(self) -> None:
        self.text = read("docs.yml")

    def test_the_guard_is_the_shared_one(self) -> None:
        self.assertRegex(job(self.text, "guard"), "(?m)" + SHARED.format("site-guard"))

    def test_the_deploy_waits_for_the_guard_and_runs_only_for_a_push_to_site(self) -> None:
        deploy = job(self.text, "deploy")
        self.assertIn("needs: [build, guard]", deploy)
        self.assertIn("needs.guard.result == 'success'", deploy)
        self.assertIn("needs.build.result == 'success'", deploy)
        self.assertIn("github.ref == 'refs/heads/site'", deploy)
        self.assertIn("production-ref: refs/heads/site", deploy)


class Release(unittest.TestCase):
    def test_the_release_moves_the_site_branch_after_the_update_feed(self) -> None:
        site = job(read("release.yml"), "site")
        self.assertIn("needs: [publish, feed]", site)
        self.assertIn("needs.publish.result == 'success'", site)
        self.assertIn("needs.feed.result == 'success'", site)
        self.assertIn("github.ref_type == 'tag'", site)
        self.assertRegex(site, "(?m)" + SHARED.format("site-move"))
        self.assertRegex(site, r"(?m)^    permissions: \{\}$")
        self.assertIn("RELEASE_BOT_APP_ID: ${{ secrets.RELEASE_BOT_APP_ID }}", site)
        self.assertIn("RELEASE_BOT_PRIVATE_KEY: ${{ secrets.RELEASE_BOT_PRIVATE_KEY }}", site)


class OnePin(unittest.TestCase):
    def test_the_three_shared_workflows_are_pinned_to_the_same_commit(self) -> None:
        pins = set()
        for name, workflow in (("publish-site.yml", "publish-site"), ("docs.yml", "site-guard"), ("release.yml", "site-move")):
            match = re.search("(?m)" + SHARED.format(workflow), read(name))
            self.assertIsNotNone(match, name)
            pins.add(match.group(1))
        self.assertEqual(len(pins), 1, pins)


if __name__ == "__main__":
    unittest.main()

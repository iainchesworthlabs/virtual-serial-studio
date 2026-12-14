#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests of rules that every workflow in .github/workflows has to keep.

    python3 -m unittest discover -s tools/ci -p "test_workflows.py" -v

They read the workflow files as text, so they need no YAML library.
"""

from __future__ import annotations

import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = sorted((ROOT / ".github" / "workflows").glob("*.yml"))
REPORTER = "icl-common-infra/actions/report-nightly-failure@"
SCHEDULED_CANCEL = "cancelled() && github.event_name == 'schedule'"


def steps_using(text: str, marker: str) -> list[list[str]]:
    """The lines of each step that has `marker` on a line of its own `uses:`."""
    lines = text.splitlines()
    found = []
    for index, line in enumerate(lines):
        if marker not in line:
            continue
        start = index
        while start > 0 and not re.match(r"^\s*- ", lines[start]):
            start -= 1
        end = index
        while end + 1 < len(lines) and not re.match(r"^\s*- ", lines[end + 1]) and lines[end + 1].strip():
            end += 1
        found.append(lines[start : end + 1])
    return found


def condition(step: list[str]) -> str:
    for line in step:
        match = re.match(r"^\s*(?:- )?if: (.*)$", line)
        if match:
            return match.group(1)
    return ""


class NightlyReporters(unittest.TestCase):
    """GitHub cancels a job that runs out of time, and failure() is false for a cancelled job."""

    def test_some_workflow_reports(self) -> None:
        self.assertTrue(any(steps_using(w.read_text(encoding="utf-8"), REPORTER) for w in WORKFLOWS))

    def test_every_reporter_runs_for_a_failure_and_for_a_timeout_of_a_scheduled_run(self) -> None:
        for workflow in WORKFLOWS:
            for step in steps_using(workflow.read_text(encoding="utf-8"), REPORTER):
                with self.subTest(workflow=workflow.name, step=step[0].strip()):
                    when = condition(step)
                    self.assertIn("failure()", when)
                    self.assertIn(SCHEDULED_CANCEL, when)
                    # A run started by hand and cancelled by hand must not open an issue.
                    self.assertNotIn("cancelled()", when.replace(SCHEDULED_CANCEL, ""))

    def test_the_check_notices_a_reporter_that_only_looks_for_failure(self) -> None:
        step = [
            "      - name: Report the failure",
            "        if: failure() && github.ref == 'refs/heads/develop'",
            f"        uses: iainchesworthlabs/{REPORTER}c412e6a # v0.1.19",
        ]
        text = "jobs:\n  a:\n    steps:\n      - run: x\n" + "\n".join(step) + "\n        with:\n          engine: e\n"
        found = steps_using(text, REPORTER)
        self.assertEqual(len(found), 1)
        self.assertNotIn(SCHEDULED_CANCEL, condition(found[0]))

    def test_the_check_notices_a_bare_cancelled(self) -> None:
        when = "${{ (failure() || cancelled()) && github.ref == 'refs/heads/develop' }}"
        self.assertNotIn(SCHEDULED_CANCEL, when)
        guarded = "${{ (failure() || (" + SCHEDULED_CANCEL + ")) && github.ref == 'refs/heads/develop' }}"
        self.assertNotIn("cancelled()", guarded.replace(SCHEDULED_CANCEL, ""))


class PlanScope(unittest.TestCase):
    """A push plans from the files it moved; only a push with no range to compare forces everything."""

    CI = ROOT / ".github" / "workflows" / "ci.yml"
    EVENTS = ("pull_request", "merge_group", "push", "workflow_dispatch", "schedule")

    def scoped_events(self, script: str) -> set[str]:
        """The events whose changed files the step lists: named before the first `git diff`."""
        head = script.split("git diff --name-only", 1)[0]
        return {event for event in self.EVENTS if re.search(rf"[\"' ]{event}[\"' )|]", head)}

    def script_of(self, text: str, name: str) -> str:
        """The `run:` script of the step called `name`, as one string."""
        lines = text.splitlines()
        for index, line in enumerate(lines):
            if re.match(r"^\s*- name: " + re.escape(name) + r"\s*$", line):
                indent = len(line) - len(line.lstrip())
                for start in range(index + 1, len(lines)):
                    if re.match(r"^\s*run: \|", lines[start]):
                        block = []
                        for body in lines[start + 1 :]:
                            if body.strip() and len(body) - len(body.lstrip()) <= indent + 2:
                                break
                            block.append(body)
                        return "\n".join(block)
        return ""

    def setUp(self) -> None:
        self.script = self.script_of(self.CI.read_text(encoding="utf-8"), "Decide scope")
        self.assertTrue(self.script, "ci.yml has no Decide scope step to check")

    def test_a_push_to_develop_is_scoped_to_its_own_range(self) -> None:
        self.assertEqual(self.scoped_events(self.script) & {"pull_request", "merge_group", "push"},
                         {"pull_request", "merge_group", "push"})

    def test_a_base_the_checkout_cannot_see_falls_back_to_everything(self) -> None:
        # A new ref pushes an all-zero "before", and a force push names a commit the checkout
        # does not have; both have to reach --force-all rather than an empty file list.
        self.assertIn("0000000000000000000000000000000000000000", self.script)
        self.assertIn("cat-file", self.script)
        self.assertIn("--force-all", self.script)

    def test_the_check_notices_a_push_that_forced_everything(self) -> None:
        old = (
            "          set -euo pipefail\n"
            '          if [ "$EVENT" = "pull_request" ] || [ "$EVENT" = "merge_group" ]; then\n'
            '            git diff --name-only "$BASE_SHA"...HEAD > "$RUNNER_TEMP/changed.txt"\n'
            "          else\n"
            "            python3 plan_gate.py --force-all > plan.txt\n"
            "          fi\n"
        )
        self.assertNotIn("push", self.scoped_events(old))


if __name__ == "__main__":
    unittest.main()

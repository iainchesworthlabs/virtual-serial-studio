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
SUMMARY_PIPE = '| tee -a "$GITHUB_STEP_SUMMARY"'
PIPEFAIL = "set -euo pipefail"


def step_block(lines: list[str], index: int) -> list[str]:
    """The lines of the step that holds `lines[index]`."""
    start = index
    while start > 0 and not re.match(r"^\s*- ", lines[start]):
        start -= 1
    end = index
    while end + 1 < len(lines) and not re.match(r"^\s*- ", lines[end + 1]) and lines[end + 1].strip():
        end += 1
    return lines[start : end + 1]


def step_name(step: list[str]) -> str:
    for line in step:
        match = re.match(r"^\s*(?:- )?name: (.*)$", line)
        if match:
            return match.group(1)
    return ""


def script_of(text: str, name: str) -> str:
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


def steps_using(text: str, marker: str) -> list[list[str]]:
    """The lines of each step that has `marker` on a line of its own `uses:`."""
    lines = text.splitlines()
    return [step_block(lines, index) for index, line in enumerate(lines) if marker in line]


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

    def setUp(self) -> None:
        self.script = script_of(self.CI.read_text(encoding="utf-8"), "Decide scope")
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


class SummaryPipelines(unittest.TestCase):
    """GitHub runs a `run:` block as bash without pipefail, so a report that
    reaches the job summary through `tee` has to ask for it or its exit status
    is thrown away and the leg passes on a report that failed."""

    CI = ROOT / ".github" / "workflows" / "ci.yml"
    REPORTS = (
        "Capture the performance suite",
        "Capture the GUI scenario",
        "Capture the unit tests",
    )

    def steps_piping(self, text: str) -> list[list[str]]:
        """The steps that write their output through `tee` into the summary."""
        lines = text.splitlines()
        return [
            step_block(lines, index)
            for index, line in enumerate(lines)
            if SUMMARY_PIPE in line
        ]

    def ci_text(self) -> str:
        return self.CI.read_text(encoding="utf-8")

    def test_a_step_piping_the_summary_keeps_the_status(self) -> None:
        for step in self.steps_piping(self.ci_text()):
            with self.subTest(step=step_name(step)):
                self.assertIn(PIPEFAIL, [line.strip() for line in step])

    def test_the_three_profiling_reports_are_the_ones_checked(self) -> None:
        names = {step_name(step) for step in self.steps_piping(self.ci_text())}
        self.assertEqual(names, set(self.REPORTS))

    def test_each_report_is_the_last_command_of_its_step(self) -> None:
        # pipefail only helps when the report decides the status of the step,
        # which it does as the last command of the pipeline.
        for name in self.REPORTS:
            script = script_of(self.ci_text(), name)
            with self.subTest(step=name):
                self.assertIn("tools/tracy_report.py", script)
                self.assertTrue(script.rstrip().endswith(SUMMARY_PIPE))

    def test_the_check_notices_a_report_whose_status_tee_eats(self) -> None:
        old = "\n".join(
            [
                "      - name: Capture the GUI scenario",
                "        run: |",
                "          ./tracy-capture -o tracy-gui.trace &",
                "          {",
                "            python3 tools/tracy_report.py tracy-gui.csv \\",
                "              --profile gui --areas",
                '          } | tee -a "$GITHUB_STEP_SUMMARY"',
            ]
        )
        steps = self.steps_piping(old)
        self.assertEqual(len(steps), 1)
        self.assertNotIn(PIPEFAIL, [line.strip() for line in steps[0]])


if __name__ == "__main__":
    unittest.main()

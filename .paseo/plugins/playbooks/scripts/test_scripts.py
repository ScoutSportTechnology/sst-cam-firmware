#!/usr/bin/env python3
"""Offline contract checks for the playbook shell entry points."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPTS = Path(__file__).parent


class ScriptTests(unittest.TestCase):
    def run_wait(self, runs, paths="tools/vision/runner.py", head="abc", merge="merge-sha"):
        with tempfile.TemporaryDirectory() as temp:
            fake_gh = Path(temp, "gh")
            fake_gh.write_text("#!/usr/bin/env bash\ncase \"$1 $2\" in\n"
                               "'pr view') if [[ \"$*\" == *potentialMergeCommit* ]]; then echo \"${MERGE_SHA:-merge-sha}\"; else echo \"${HEAD_SHA:-abc}\"; fi;;\n"
                               "'pr diff') echo \"${PATHS:-tools/vision/runner.py}\";;\n"
                               "'run list') if [[ \"$*\" == *merge-sha* ]]; then echo \"${RUNS:-[]}\"; else echo '[]'; fi;;\nesac\n")
            fake_gh.chmod(0o755)
            env = dict(os.environ, PATH=f"{temp}:{os.environ['PATH']}",
                       HEAD_SHA=head, PATHS=paths, RUNS=json.dumps(runs),
                       MERGE_SHA=merge,
                       PLAYBOOK_INPUT_PR_URL="https://example.test/pull/1",
                       PLAYBOOK_INPUT_SHA="abc", PLAYBOOK_INPUT_BASE="development")
            return subprocess.run([SCRIPTS / "wait-ci.sh"], env=env,
                                  capture_output=True, text=True, check=False)

    def test_waits_for_ci_run(self):
        result = self.run_wait([])
        self.assertEqual(result.returncode, 75, result.stdout + result.stderr)

    def run_checks(self, area, paths):
        with tempfile.TemporaryDirectory() as temp:
            fake_git = Path(temp, "git")
            fake_git.write_text("#!/usr/bin/env bash\n"
                                "if [ \"$1\" = diff ]; then printf '%s\\n' \"$DIFF_PATHS\"; fi\n")
            fake_git.chmod(0o755)
            fake_just = Path(temp, "just")
            fake_just.write_text("#!/usr/bin/env bash\necho \"just $*\"\n")
            fake_just.chmod(0o755)
            env = dict(os.environ, PLAYBOOK_INPUT_AREA=area, DIFF_PATHS=paths,
                       PLAYBOOK_INPUT_BASE="development", PATH=f"{temp}:{os.environ['PATH']}")
            return subprocess.run([SCRIPTS / "checks.sh"], cwd=temp, env=env,
                                  capture_output=True, text=True, check=False)

    def test_docs_area_cannot_skip_code_diff(self):
        result = self.run_checks("docs", "src/main.cpp")
        self.assertEqual(result.returncode, 1)
        self.assertIn("Docs area includes CI-triggering paths", result.stdout)

    def test_firmware_area_runs_full_pre_pr_gate(self):
        result = self.run_checks("firmware", "src/main.cpp")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("just ci\n", result.stdout)
        self.assertNotIn("just ci changed", result.stdout)

    def test_docs_only_skips_actions(self):
        result = self.run_wait([], paths="docs/readme.md")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_passes_matching_pull_request_merge_run(self):
        result = self.run_wait([{"workflowName": "ci", "status": "completed",
                                "conclusion": "success", "databaseId": 1,
                                "createdAt": "2026-01-01T00:00:00Z"}])
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_waits_when_merge_commit_changed(self):
        result = self.run_wait([{"workflowName": "ci", "status": "completed",
                                "conclusion": "success", "databaseId": 1,
                                "createdAt": "2026-01-01T00:00:00Z"}], merge="other-merge")
        self.assertEqual(result.returncode, 75, result.stdout + result.stderr)

    def test_rejects_changed_head(self):
        result = self.run_wait([], head="different")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

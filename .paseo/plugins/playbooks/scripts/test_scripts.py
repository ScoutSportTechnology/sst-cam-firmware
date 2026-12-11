#!/usr/bin/env python3
"""Offline contract checks for the playbook shell entry points."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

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

    def run_hil(self, session_rc=0, power="off", commands="bash tests/hil-smoke.sh"):
        with tempfile.TemporaryDirectory() as temp:
            fake_device = Path(temp, "jetson-hil.sh")
            fake_device.write_text("#!/usr/bin/env bash\n"
                                   "if [ \"$1\" = status ]; then echo \"$POWER_STATE\"; exit 0; fi\n"
                                   "printf '%s\\n' \"$*\" >> \"$CALLS\"\n"
                                   "exit \"$SESSION_RC\"\n")
            fake_device.chmod(0o755)
            script = Path(temp, "run-hil.sh")
            script.write_text((SCRIPTS / "run-hil.sh").read_text().replace(
                "/root/.config/opencode/skills/jetson-hil/jetson-hil.sh", str(fake_device)))
            script.chmod(0o755)
            calls = Path(temp, "calls")
            env = dict(os.environ, PLAYBOOK_INPUT_COMMANDS=commands,
                       SESSION_RC=str(session_rc), POWER_STATE=power, CALLS=str(calls))
            result = subprocess.run([script], env=env, capture_output=True,
                                    text=True, check=False)
            return result, calls.read_text() if calls.exists() else ""

    def test_hil_session_reports_duration_and_exit_code(self):
        result, calls = self.run_hil()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(calls, "session -- bash -c bash tests/hil-smoke.sh\n")
        summary = json.loads(result.stdout.splitlines()[-1])["summary"]
        self.assertIn("duration", summary)
        self.assertIn("exit code 0", summary)

    def test_hil_session_failure_still_checks_power(self):
        result, calls = self.run_hil(session_rc=42)
        self.assertEqual(result.returncode, 42)
        self.assertEqual(calls.count("session --"), 1)
        self.assertIn("exit code 42", json.loads(result.stdout.splitlines()[-1])["summary"])

    def test_hil_session_rejects_power_left_on(self):
        result, _ = self.run_hil(power="on")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("power state on", json.loads(result.stdout.splitlines()[-1])["summary"])

    def test_waits_for_ci_run(self):
        result = self.run_wait([])
        self.assertEqual(result.returncode, 75, result.stdout + result.stderr)

    def run_checks(self, area, paths):
        with tempfile.TemporaryDirectory() as temp:
            fake_git = Path(temp, "git")
            fake_git.write_text("#!/usr/bin/env bash\n"
                                "if [ \"$1\" = diff ]; then\n"
                                "  [ \"$3\" = 'origin/development...HEAD' ] || exit 44\n"
                                "  printf '%s\\n' \"$DIFF_PATHS\"\n"
                                "fi\n")
            fake_git.chmod(0o755)
            fake_just = Path(temp, "just")
            fake_just.write_text("#!/usr/bin/env bash\necho \"just $*\"\nexit \"${JUST_RC:-0}\"\n")
            fake_just.chmod(0o755)
            fake_python = Path(temp, "python3")
            fake_python.write_text("#!/usr/bin/env bash\necho \"python3 $*\"\n")
            fake_python.chmod(0o755)
            fake_docker = Path(temp, "docker")
            fake_docker.write_text("#!/usr/bin/env bash\necho \"docker $*\"\n")
            fake_docker.chmod(0o755)
            Path(temp, "compiler-image").mkdir()
            Path(temp, "compiler-image", "DIGEST").write_text("sha256:offline-test\n")
            env = dict(os.environ, PLAYBOOK_INPUT_AREA=area, DIFF_PATHS=paths,
                       PLAYBOOK_INPUT_BASE="development", PATH=f"{temp}:{os.environ['PATH']}")
            return subprocess.run([SCRIPTS / "checks.sh"], cwd=temp, env=env,
                                  capture_output=True, text=True, check=False)

    def test_vision_area_runs_full_gate_and_vision_checks(self):
        result = self.run_checks("vision", "tools/vision/identity_audit.py")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("just ci\n", result.stdout)
        self.assertIn("python3 -m unittest discover -s tools/vision -p test_*.py -v", result.stdout)
        self.assertIn("docker run", result.stdout)
        self.assertIn("libsst_tensorrt_detector.so", result.stdout)
        self.assertIn("libsst_detector_still.so", result.stdout)
        self.assertIn("Checks passed for vision", result.stdout)

    def test_vision_area_fails_when_full_gate_fails(self):
        with mock.patch.dict(os.environ, {"JUST_RC": "17"}):
            result = self.run_checks("vision", "tools/vision/identity_audit.py")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Full just ci failed", result.stdout)
        self.assertNotIn("python3 -m unittest", result.stdout)
        self.assertNotIn("Checks passed", result.stdout)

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

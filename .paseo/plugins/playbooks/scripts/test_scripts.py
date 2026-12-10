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
    def run_wait(self, runs, paths="tools/vision/runner.py", head="abc"):
        with tempfile.TemporaryDirectory() as temp:
            fake_gh = Path(temp, "gh")
            fake_gh.write_text("#!/usr/bin/env bash\ncase \"$1 $2\" in\n"
                               "'pr view') echo \"${HEAD_SHA:-abc}\";;\n"
                               "'pr diff') echo \"${PATHS:-tools/vision/runner.py}\";;\n"
                               "'run list') echo \"${RUNS:-[]}\";;\nesac\n")
            fake_gh.chmod(0o755)
            env = dict(os.environ, PATH=f"{temp}:{os.environ['PATH']}",
                       HEAD_SHA=head, PATHS=paths, RUNS=json.dumps(runs),
                       PLAYBOOK_INPUT_PR_URL="https://example.test/pull/1",
                       PLAYBOOK_INPUT_SHA="abc", PLAYBOOK_INPUT_BASE="development")
            return subprocess.run([SCRIPTS / "wait-ci.sh"], env=env,
                                  capture_output=True, text=True, check=False)

    def test_waits_for_ci_run(self):
        result = self.run_wait([])
        self.assertEqual(result.returncode, 75, result.stdout + result.stderr)

    def test_docs_only_skips_actions(self):
        result = self.run_wait([], paths="docs/readme.md")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_rejects_changed_head(self):
        result = self.run_wait([], head="different")
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

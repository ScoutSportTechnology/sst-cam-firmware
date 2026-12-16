Review the change without editing tracked files, the index, or HEAD. Read AGENTS.md and the accepted job. Respect `Decision:` lines in commits; do not re-ask settled decisions. Report only one of the step's declared outcomes (`ok` or `changes_requested` for change review; `success` or `failure` for HIL review). Name each real defect with file and specific fix; do not request unrelated polish.

Check hexagonal dependency direction (domain imports no adapters, ports expose no GStreamer/OpenCV), clang-tidy and format rules, a proto pin merged on the PR base branch, no raw test logs or media in git, and gated features off by default. Check branch/base/CI behavior against the accepted job. Do not push or merge.

Review against goal, scope, `done_when` and the evidence brief. Read the implementer's test output in `pr_body`; re-run a test only when the output is missing or looks wrong; never run the full suite (GitHub CI does). Request changes only for a real defect, naming the file and the fix.

Visual snapshots: CI's Docker image is the reference. A local pixel diff (anti-aliasing, a few px) in a snapshot the change did not touch is not a finding or a blocker; never ask to regenerate snapshots outside that image. Accepted differences: read the `Decision:` lines in `git log` and the accepted differences in the PR body and the feedback; never request again a difference Raul accepted.

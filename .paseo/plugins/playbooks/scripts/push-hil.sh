#!/usr/bin/env bash
set -euo pipefail
branch=$(git branch --show-current)
[[ "$branch" =~ ^playbooks/hil-[a-zA-Z0-9_-]+$ ]] || { echo '{"summary":"Expected the isolated HIL worktree branch"}'; exit 1; }
[ -z "$(git status --porcelain)" ] || { echo '{"summary":"Commit all preparation before pushing"}'; exit 1; }
git push origin "HEAD:refs/heads/$branch"
printf '{"summary":"HIL scripts committed and backed up to origin before device approval"}\n'

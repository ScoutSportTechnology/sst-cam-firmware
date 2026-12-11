#!/usr/bin/env bash
set -euo pipefail
branch=${PLAYBOOK_INPUT_BRANCH:?}
base=${PLAYBOOK_INPUT_BASE:?}
title=${PLAYBOOK_INPUT_PR_TITLE:?}
body=${PLAYBOOK_INPUT_PR_BODY:?}
[[ "$branch" =~ ^(feat|fix|chore|ci|docs|hotfix|release)/[a-zA-Z0-9][a-zA-Z0-9._/-]*$ ]] || { echo '{"summary":"Invalid PR branch name"}'; exit 1; }
[[ "$title" =~ ^(feat|fix|chore|ci|docs|test|refactor|perf|build|revert)(\([a-zA-Z0-9_-]+\))?!?:[[:space:]].+ ]] || { echo '{"summary":"PR title must be a Conventional Commit"}'; exit 1; }
[[ "$base" = development || "$base" = main || "$base" =~ ^release/[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo '{"summary":"Invalid PR base"}'; exit 1; }
git push origin "HEAD:refs/heads/$branch"
sha=$(git rev-parse HEAD)
url=$(gh pr list --head "$branch" --base "$base" --state open --json url --jq '.[0].url // empty')
if [ -z "$url" ]; then
  url=$(gh pr create --head "$branch" --base "$base" --title "$title" --body "$body")
fi
python3 -c 'import json,sys; print(json.dumps({"summary":"PR ready", "outputs":{"sha":sys.argv[1],"pr_url":sys.argv[2]}}))' "$sha" "$url"

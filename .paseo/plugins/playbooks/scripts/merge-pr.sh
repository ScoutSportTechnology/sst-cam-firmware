#!/usr/bin/env bash
set -euo pipefail
url=${PLAYBOOK_INPUT_PR_URL:?}
sha=${PLAYBOOK_INPUT_SHA:?}
base=${PLAYBOOK_INPUT_BASE:?}
[ "$base" = development ] || { echo '{"summary":"Automated squash merge is only allowed into development; main and release require human-controlled merges"}'; exit 1; }
[ "$(gh pr view "$url" --json headRefOid --jq .headRefOid)" = "$sha" ] || { echo '{"summary":"PR head changed; return to checks"}'; exit 1; }
gh pr merge "$url" --squash --match-head-commit "$sha"
printf '{"summary":"PR squash-merged after approval"}\n'

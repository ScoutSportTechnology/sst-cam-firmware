#!/usr/bin/env bash
set -euo pipefail
url=${PLAYBOOK_INPUT_PR_URL:?}
sha=${PLAYBOOK_INPUT_SHA:?}
base=${PLAYBOOK_INPUT_BASE:?}
case "$base" in
  development) method=--squash ;;
  main)
    # main's ruleset needs 1 approving review: the approve_main gate comes first, Raul approves on GitHub.
    [ "$(gh pr view "$url" --json reviewDecision --jq .reviewDecision)" = APPROVED ] || { echo '{"summary":"main needs Raul'"'"'s GitHub approval before the merge"}'; exit 1; }
    method=--merge ;;
  *) echo '{"summary":"Automated merges go only into development, or into main after approval"}'; exit 1 ;;
esac
[ "$(gh pr view "$url" --json headRefOid --jq .headRefOid)" = "$sha" ] || { echo '{"summary":"PR head changed; return to checks"}'; exit 1; }
gh pr merge "$url" "$method" --match-head-commit "$sha"
printf '{"summary":"PR merged after green CI"}\n'

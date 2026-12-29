#!/usr/bin/env bash
set -euo pipefail
url=${PLAYBOOK_INPUT_PR_URL:?}
sha=${PLAYBOOK_INPUT_SHA:?}
base=${PLAYBOOK_INPUT_BASE:?}
head=$(gh pr view "$url" --json headRefOid --jq .headRefOid) || head=
if [ "$head" != "$sha" ]; then
  # Right after a push GitHub can still return the previous head: an older commit of this
  # branch means wait. Any other commit was pushed by someone else.
  if [ -z "$head" ] || git merge-base --is-ancestor "$head" "$sha" 2>/dev/null; then
    echo '{"summary":"Waiting for GitHub to show the pushed commit"}'
    exit 75
  fi
  echo '{"summary":"PR head changed since checks; rebuild and reopen"}'
  exit 1
fi
# Only the current PR head matters; never use checks/statuses endpoints here.
paths=$(gh pr diff "$url" --name-only)
if [ "$base" != main ] && ! printf '%s\n' "$paths" | grep -Eq '^(src|tests|tools|cmake|compiler-image|scripts|deploy|proto|conan|\.devcontainer|\.github/workflows)/|^(justfile|CMakeLists.txt|CMakePresets.json|conanfile.py|conan.lock)$'; then
  printf '{"summary":"No CI run expected for docs-only PR"}\n'
  exit 0
fi
# GitHub records pull_request runs under the PR head commit (run.head_sha), not the
# test merge commit, so look them up by the head SHA verified above.
runs=$(gh run list --commit "$sha" --event pull_request --limit 100 --json workflowName,status,conclusion,databaseId,createdAt)
set +e
out=$(python3 - "$runs" <<'PY'
import json
import sys
runs = sorted(json.loads(sys.argv[1]), key=lambda r: r['createdAt'], reverse=True)
latest = {r['workflowName']: r for r in reversed(runs)}
ci = latest.get('ci')
if not ci or ci['status'] != 'completed':
    print(json.dumps({'summary': 'Waiting for ci Actions run'}))
    sys.exit(75)
if ci['conclusion'] != 'success':
    print(ci['databaseId'])
    sys.exit(3)
print(json.dumps({'summary': 'CI Actions run passed'}))
PY
)
rc=$?
set -e
if [ "$rc" = 3 ]; then
  jq -cn --arg s "$(bash "$(dirname "$0")/ci-failure.sh" "${PLAYBOOK_INPUT_BASE:-development}" "$out")" '{summary: $s}'
  exit 1
fi
printf '%s\n' "$out"
exit "$rc"

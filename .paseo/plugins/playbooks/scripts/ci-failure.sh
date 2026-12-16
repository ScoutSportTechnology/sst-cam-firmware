#!/usr/bin/env bash
# Usage: ci-failure.sh <base branch> <run id>[=<workflow name>]...
# Saves the failed jobs' logs on the box and prints one summary line for the next implementer,
# flagging workflows that also fail on the base branch (known base failures).
set -uo pipefail
base="$1"; shift
dir="/root/scratch/ci-logs/${PLAYBOOK_RUN_ID:-manual}"
mkdir -p "$dir"
log="$dir/$(date +%Y%m%dT%H%M%S).log"
: > "$log"
summary=""
for arg in "$@"; do
  id="${arg%%=*}"
  name="${arg#*=}"
  [ "$name" = "$arg" ] && name="$(gh run view "$id" --json workflowName --jq .workflowName 2>/dev/null || echo "run $id")"
  { echo "### $name (run $id)"; gh run view "$id" --log-failed 2>&1 | tail -n 400; } >> "$log"
  known=""
  last="$(gh run list --branch "$base" --workflow "$name" --limit 1 --json conclusion --jq '.[0].conclusion // empty' 2>/dev/null || :)"
  [ "$last" = failure ] && known=" (also failing on $base: known base failure)"
  summary+="$name run $id failed$known; "
done
errors="$(grep -iE 'error|fail|✘|×' "$log" | grep -v '^###' | tail -n 15 | cut -c 1-200 | tr '\n' ' ')"
printf 'CI failed: %sfull log: %s. Last errors: %s\n' "$summary" "$log" "$errors"

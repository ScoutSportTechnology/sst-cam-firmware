#!/usr/bin/env bash
# Runs sync-pr.sh (main -> development) for every repo of the release promotion PRs.
set -uo pipefail
urls="${PLAYBOOK_INPUT_PR_URLS:?}"
pending=0
for url in $urls; do
  repo="$(sed -E 's#https://github.com/([^/]+/[^/]+)/pull/.*#\1#' <<<"$url")"
  out="$(PLAYBOOK_INPUT_SYNC_REPO="$repo" bash "$(dirname "$0")/sync-pr.sh")"; rc=$?
  [ "$rc" = 75 ] && { pending=1; continue; }
  [ "$rc" = 0 ] || { printf '%s\n' "$out"; exit "$rc"; }
  [ "$(tail -n 1 <<<"$out" | jq -r '.outcome // empty')" = conflict ] && { tail -n 1 <<<"$out"; exit 0; }
done
[ "$pending" = 1 ] && exit 75
jq -cn --arg s "main synced into development for: $urls" '{outcome: "merged", summary: $s}'

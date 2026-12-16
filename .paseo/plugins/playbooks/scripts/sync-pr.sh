#!/usr/bin/env bash
# PR from the production branch to the integration branch after a hotfix or release merge.
# Exit 75 while CI runs; outcome "conflict" stops at Raul's gate; outcome "merged" when done.
set -uo pipefail
from="${SYNC_FROM:-main}"
to="${SYNC_TO:-development}"
repo="${PLAYBOOK_INPUT_SYNC_REPO:-}"
R=(); [ -n "$repo" ] && R=(-R "$repo")
url="$(gh pr list "${R[@]}" --head "$from" --base "$to" --state open --json url --jq '.[0].url // empty')" || exit 75
if [ -z "$url" ]; then
  ahead="$(gh api "repos/{owner}/{repo}/compare/$to...$from" --jq .ahead_by 2>/dev/null || echo 1)"
  [ -n "$repo" ] && ahead="$(gh api "repos/$repo/compare/$to...$from" --jq .ahead_by 2>/dev/null || echo 1)"
  if [ "$ahead" = 0 ]; then jq -cn --arg s "$to already contains $from" '{outcome: "merged", summary: $s}'; exit 0; fi
  url="$(gh pr create "${R[@]}" --head "$from" --base "$to" --title "chore: sync $from into $to" --body "Automatic sync after a merge into $from.")" || exit 1
fi
info="$(gh pr view "$url" --json mergeable,headRefOid,state)" || exit 75
[ "$(jq -r .state <<<"$info")" = MERGED ] && { jq -cn '{outcome: "merged", summary: "Sync PR already merged"}'; exit 0; }
case "$(jq -r .mergeable <<<"$info")" in
  CONFLICTING) jq -cn --arg s "Sync PR $url has conflicts" '{outcome: "conflict", summary: $s}'; exit 0 ;;
  UNKNOWN) exit 75 ;;
esac
sha="$(jq -r .headRefOid <<<"$info")"
runs="$(gh run list "${R[@]}" --commit "$sha" --limit 100 --json workflowName,status,conclusion,createdAt)" || exit 75
latest="$(jq -c 'group_by(.workflowName) | map(max_by(.createdAt))' <<<"$runs")"
[ "$(jq length <<<"$latest")" -gt 0 ] || exit 75
jq -e 'all(.status == "completed")' <<<"$latest" >/dev/null || exit 75
jq -e 'all(.conclusion == "success")' <<<"$latest" >/dev/null || { jq -cn --arg s "Sync PR $url: CI failed" '{outcome: "conflict", summary: $s}'; exit 0; }
gh pr merge "$url" --merge --match-head-commit "$sha" >&2 || exit 1
jq -cn --arg s "Synced $from into $to ($url)" '{outcome: "merged", summary: $s}'

#!/usr/bin/env bash
# Merges the release promotion PRs into main once Raul approved each on GitHub and CI is green.
# Exit 75 while waiting; outputs the merged URLs.
set -uo pipefail
urls="${PLAYBOOK_INPUT_PR_URLS:?}"
for url in $urls; do
  info="$(gh pr view "$url" --json state,reviewDecision,mergeStateStatus,headRefOid,baseRefName)" || exit 75
  [ "$(jq -r .state <<<"$info")" = MERGED ] && continue
  [ "$(jq -r .baseRefName <<<"$info")" = main ] || { jq -cn --arg s "$url does not target main" '{summary: $s}'; exit 1; }
  [ "$(jq -r .reviewDecision <<<"$info")" = APPROVED ] || { echo "Waiting for Raul's GitHub approval on $url" >&2; exit 75; }
  case "$(jq -r .mergeStateStatus <<<"$info")" in
    CLEAN) ;;
    DIRTY) jq -cn --arg s "$url has conflicts with main" '{summary: $s}'; exit 1 ;;
    *) echo "Waiting for CI on $url" >&2; exit 75 ;;
  esac
  gh pr merge "$url" --merge --match-head-commit "$(jq -r .headRefOid <<<"$info")" >&2 || exit 1
done
jq -cn --arg s "Merged into main: $urls" '{summary: $s}'

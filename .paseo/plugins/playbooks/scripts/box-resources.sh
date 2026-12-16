#!/usr/bin/env bash
# Reports this box's free RAM, CPU load and active playbook runs, and whether
# it has room for more work. Advisory only: it never blocks a launch.
# Usage: box-resources.sh
# Env: MIN_FREE_MB (default 4096), MAX_LOAD_PER_CORE (default 1.0),
#      PLAYBOOK_RUNS_DIR (default: the plugin's runs directory).
set -euo pipefail

runs_dir="${PLAYBOOK_RUNS_DIR:-/root/.paseo/plugin-data/lerenn/paseo-playbooks/runs}"
min_free_mb="${MIN_FREE_MB:-4096}"
max_load="${MAX_LOAD_PER_CORE:-1.0}"

cores=$(nproc)
total_mb=$(awk '/^MemTotal:/ {print int($2/1024)}' /proc/meminfo)
free_mb=$(awk '/^MemAvailable:/ {print int($2/1024)}' /proc/meminfo)
read -r _ load5 _ < /proc/loadavg

active="unknown"
if [ -d "$runs_dir" ] && command -v jq >/dev/null 2>&1; then
  active=$(find "$runs_dir" -maxdepth 1 -name '*.json' -exec jq -r '.status // empty' {} + 2>/dev/null \
    | grep -cvE '^(completed|canceled|cancelled|failed)$' || true)
fi

reasons=()
if [ "$free_mb" -lt "$min_free_mb" ]; then
  reasons+=("free RAM ${free_mb} MB is below ${min_free_mb} MB")
fi
if awk -v l="$load5" -v c="$cores" -v m="$max_load" 'BEGIN { exit !(l > c * m) }'; then
  reasons+=("5-minute load ${load5} is above ${cores} cores x ${max_load}")
fi

state="free RAM ${free_mb}/${total_mb} MB, load ${load5} on ${cores} cores, active runs ${active}"
if [ "${#reasons[@]}" -eq 0 ]; then
  outcome=ok
  summary="Box has room: ${state}."
else
  outcome=short
  joined=$(printf '%s; ' "${reasons[@]}")
  summary="Box is short of resources (${joined%; }): ${state}. Give it more RAM/CPU or wait for a run to end before adding work."
fi

echo "$summary"
jq -cn --arg o "$outcome" --arg s "$summary" --arg f "$free_mb" --arg t "$total_mb" \
  --arg l "$load5" --arg c "$cores" --arg a "$active" \
  '{outcome:$o, summary:$s, outputs:{free_mb:$f, total_mb:$t, load5:$l, cores:$c, active_runs:$a}}'

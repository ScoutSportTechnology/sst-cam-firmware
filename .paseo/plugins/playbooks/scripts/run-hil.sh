#!/usr/bin/env bash
set -uo pipefail
hil=/root/.config/opencode/skills/jetson-hil/jetson-hil.sh
commands=${PLAYBOOK_INPUT_COMMANDS:?exact HIL commands required}
start=$(date +%s)
"$hil" session -- bash -c "$commands"
rc=$?
state=$("$hil" status) || state=unknown
duration=$(( $(date +%s) - start ))
if [ "$state" != off ]; then
  printf 'Jetson power state is %s after the session\n' "$state" >&2
  [ "$rc" -ne 0 ] || rc=1
fi
python3 -c 'import json,sys; print(json.dumps({"summary": "HIL session duration " + sys.argv[1] + "s, exit code " + sys.argv[2] + ", power state " + sys.argv[3]}))' "$duration" "$rc" "$state"
exit "$rc"

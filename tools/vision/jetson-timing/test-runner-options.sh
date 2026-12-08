#!/usr/bin/env bash
# Reject the flag the Jetson's captured TensorRT 10.16 help explicitly rejects.
set -euo pipefail
script="${1:-tools/vision/jetson-timing/run-on-jetson.sh}"
if grep -Eq '^[[:space:]]*--includeDataTransfers([[:space:]]|$)' "$script"; then
  echo 'Jetson trtexec 10.16 rejects --includeDataTransfers; transfers are enabled by default' >&2
  exit 1
fi
bash -n "$script"
# Preflight must reuse both nonempty engines and smoke every engine before long runs.
for model in 512-b4 640-b2; do
  # shellcheck disable=SC2016
  grep -Fq 'test -s "$engine"' "$script" || { echo 'missing engine reuse gate' >&2; exit 1; }
  # shellcheck disable=SC2016
  grep -Fq 'reused $model' "$script" || { echo "missing $model reuse log" >&2; exit 1; }
done
grep -Fq -- '--duration=1 --warmUp=200' "$script" || { echo 'missing short engine smoke' >&2; exit 1; }
grep -Fq '=== Performance summary ===' "$script" || { echo 'missing smoke output gate' >&2; exit 1; }
grep -Fq 'baseline 512-b4 640-b2' "$script" || { echo 'missing three-engine smoke list' >&2; exit 1; }
grep -Fq 'SST_X264_PRESET=veryfast' "$script" || { echo 'missing firmware preset gate' >&2; exit 1; }
grep -Fq 'SST_REC_BITRATE_KBPS=8000' "$script" || { echo 'missing firmware bitrate gate' >&2; exit 1; }
grep -Fq 'timing-2026-12-08-r2' "$script" || { echo 'run 2 must not overwrite run 1' >&2; exit 1; }
grep -Fq 'timing-2026-12-08-r2' tools/vision/jetson-timing/session.sh || { echo 'session collector must use run 2 directory' >&2; exit 1; }
grep -Fq 'smoke-*.log' tools/vision/jetson-timing/session.sh || { echo 'session must collect smoke logs' >&2; exit 1; }

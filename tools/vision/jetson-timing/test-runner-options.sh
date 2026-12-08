#!/usr/bin/env bash
# Reject the flag the Jetson's captured TensorRT 10.16 help explicitly rejects.
set -euo pipefail
script="${1:-tools/vision/jetson-timing/run-on-jetson.sh}"
if grep -Eq '^[[:space:]]*--includeDataTransfers([[:space:]]|$)' "$script"; then
  echo 'Jetson trtexec 10.16 rejects --includeDataTransfers; transfers are enabled by default' >&2
  exit 1
fi
bash -n "$script"

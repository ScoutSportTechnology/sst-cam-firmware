#!/usr/bin/env bash
# Exactly once, only after approval: jetson-hil.sh session -- bash tools/vision/jetson-timing/session.sh
set -euo pipefail
J=/root/.config/opencode/skills/jetson-hil/jetson-hil.sh
E=/root/setup/vision-p2-detector-timing
R=/home/sst/vision-p2-detector
SSH=(ssh -o BatchMode=yes -o StrictHostKeyChecking=yes -i /root/.ssh/jetson_ed25519 sst@10.10.1.30)
SCP=(scp -q -o BatchMode=yes -o StrictHostKeyChecking=yes -i /root/.ssh/jetson_ed25519)
restore() {
  local rc=$?
  trap - EXIT
  mkdir -p "$E/timing-2026-12-08-r2"
  for pattern in 'build-*.log' 'trtexec-*.log' 'tegrastats-*.log' 'system-*.log' 'capture-*.log' 'load-*.txt' 'smoke-*.log' 'firmware-smoke.txt'; do
    "${SCP[@]}" "sst@10.10.1.30:$R/timing-2026-12-08-r2/$pattern" "$E/timing-2026-12-08-r2/" 2>/dev/null || true
  done
  test -s "$E/timing-2026-12-08-r2/trtexec-idle-baseline.log" || { echo 'could not collect timing logs' >&2; rc=1; }
  "$J" run -- 'sudo -n systemctl start sst-cam-firmware && systemctl is-active --quiet sst-cam-firmware' || { echo 'normal service did not restore' >&2; rc=1; }
  exit "$rc"
}
"$J" run -- "test -s $R/rfdetr-small.engine && mkdir -p $R/timing-2026-12-08-r2"
"${SCP[@]}" "$E/rfdetr-small-512-b4.onnx" "$E/rfdetr-small-640-b2.onnx" tools/vision/jetson-timing/run-on-jetson.sh "sst@10.10.1.30:$R/"
trap restore EXIT
"$J" run -- 'sudo -n systemctl stop sst-cam-firmware'
"${SSH[@]}" "bash $R/run-on-jetson.sh"

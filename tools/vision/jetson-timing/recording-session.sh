#!/usr/bin/env bash
# Only after explicit Raul approval: jetson-hil.sh session -- bash tools/vision/jetson-timing/recording-session.sh
set -euo pipefail
J=/root/.config/opencode/skills/jetson-hil/jetson-hil.sh
E="/root/setup/vision-p2-detector-640/$(date -u +%Y%m%dT%H%M%SZ)-$$"
R=/home/sst/vision-p2-detector
SSH=(ssh -o BatchMode=yes -o StrictHostKeyChecking=yes -i /root/.ssh/jetson_ed25519 sst@10.10.1.30)
SCP=(scp -q -o BatchMode=yes -o StrictHostKeyChecking=yes -i /root/.ssh/jetson_ed25519)
mkdir -p "$E"
restore() {
  local rc=$?
  trap - EXIT
  "${SSH[@]}" 'sudo -n systemctl start sst-cam-firmware && systemctl is-active --quiet sst-cam-firmware' || rc=1
  "${SSH[@]}" "cd '$R' && tar -czf - recording-640-*" > "$E/device-evidence.tar.gz" 2> "$E/collection-error.log" || rc=1
  exit "$rc"
}
"$J" run -- "test -s $R/rfdetr-small.engine && test -s $R/rfdetr-small-640-b2.engine && mkdir -p $R/firmware/bin"
trap restore EXIT
"${SCP[@]}" build/test/bin/sst_cam_firmware build/test/bin/libsst_argus_hardware.so build/test/bin/libsst_tensorrt_detector.so build/test/bin/libsst_detector_still.so "sst@10.10.1.30:$R/firmware/bin/"
"${SCP[@]}" tools/vision/jetson-timing/check-recording.py tools/vision/jetson-timing/check-640-still.py tools/vision/jetson-timing/recording-run.sh /root/setup/vision-p2-detector-640/still-reference/cam0-640-reference.png /root/setup/vision-p2-detector-640/still-reference/640-onnx-reference.json "sst@10.10.1.30:$R/firmware/"
"${SSH[@]}" 'sudo -n systemctl stop sst-cam-firmware && ! systemctl is-active --quiet sst-cam-firmware'
"${SSH[@]}" "bash $R/firmware/recording-run.sh" | tee "$E/session-summary.log"

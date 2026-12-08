#!/usr/bin/env bash
# Device-only runner. A single firmware process owns both sensors and the recorder.
set -euo pipefail
R=/home/sst/vision-p2-detector
E="$R/recording-640-$(date -u +%Y%m%dT%H%M%SZ)"
FIRMWARE="$R/firmware/bin/sst_cam_firmware"
mkdir -p "$E"
command -v ffprobe >/dev/null
command -v ffmpeg >/dev/null
command -v tegrastats >/dev/null
test -x "$FIRMWARE"
for lib in libsst_argus_hardware.so libsst_tensorrt_detector.so libsst_detector_still.so; do
  test -s "$R/firmware/bin/$lib"
done
for label in 512 640; do
  engine="$R/rfdetr-small.engine"
  if [[ "$label" == 640 ]]; then engine="$R/rfdetr-small-640-b2.engine"; fi
  test -s "$engine"
done
systemctl is-active --quiet sst-cam-firmware && { echo 'stop normal service before this script' >&2; exit 1; }
export SST_ENABLE_VISION_DETECTOR=1 SST_DETECTOR_ENGINE="$R/rfdetr-small-640-b2.engine"
export SST_DETECTOR_STILL="$R/firmware/cam0-640-reference.png"
"$FIRMWARE" --detector-still > "$E/still-640.log" 2>&1
python3 "$R/firmware/check-640-still.py" "$R/firmware/640-onnx-reference.json" "$E/still-640.log" | tee "$E/check-still-640.txt"
telemetry_pid=''
system_pid=''
cleanup() {
  for pid in "$telemetry_pid" "$system_pid"; do
    if [[ -n "$pid" ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
  done
  echo "HIL evidence: $E"
}
trap cleanup EXIT
# Both short gates precede either long run.
for seconds in 5 600; do
  for label in 512 640; do
    engine="$R/rfdetr-small.engine"
    if [[ "$label" == 640 ]]; then engine="$R/rfdetr-small-640-b2.engine"; fi
    name="$label-$seconds"
    mp4="$E/$name.mp4"
    export SST_HIL=1 SST_ENABLE_VISION_DETECTOR=1 SST_DETECTOR_ENGINE="$engine" SST_HIL_RECORD_OUTPUT="$mp4"
    if [[ "$seconds" == 600 ]]; then
      tegrastats --interval 1000 --logfile "$E/tegrastats-$name.log" > /dev/null 2>&1 &
      telemetry_pid=$!
      (while :; do date -u +%FT%TZ; awk '/^MemAvailable:/ {print}' /proc/meminfo; ps -eo pid,comm,%cpu,rss --sort=-%cpu | head -12; sleep 1; done) > "$E/system-$name.log" &
      system_pid=$!
    fi
    "$FIRMWARE" --hil-record "$seconds" > "$E/firmware-$name.log" 2>&1
    if [[ "$seconds" == 600 ]]; then
      kill "$telemetry_pid" "$system_pid" 2>/dev/null || true
      wait "$telemetry_pid" "$system_pid" 2>/dev/null || true
      telemetry_pid='' system_pid=''
    fi
    python3 "$R/firmware/check-recording.py" "$E/firmware-$name.log" "$mp4" "$seconds" | tee "$E/check-$name.txt"
  done
done

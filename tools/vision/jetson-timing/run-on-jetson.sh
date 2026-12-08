#!/usr/bin/env bash
# Only run inside jetson-hil.sh session. Never change the default detector engine.
set -euo pipefail
R=/home/sst/vision-p2-detector
E="$R/timing-2026-12-08-r2"
mkdir -p "$E"
command -v trtexec >/dev/null
command -v tegrastats >/dev/null
command -v gst-launch-1.0 >/dev/null
for model in 512-b4 640-b2; do
  engine="$R/rfdetr-small-$model.engine"
  if test -s "$engine"; then
    echo "reused $model: $engine" | tee "$E/build-$model.log"
  else
    test -s "$R/rfdetr-small-$model.onnx"
    trtexec --onnx="$R/rfdetr-small-$model.onnx" --saveEngine="$engine" --fp16 --skipInference > "$E/build-$model.log" 2>&1
    test -s "$engine"
    echo "built $model: $engine" | tee -a "$E/build-$model.log"
  fi
done
test -s "$R/rfdetr-small.engine"

# Preflight: all three engines must run before committing to any 130 s run.
for variant in baseline 512-b4 640-b2; do
  engine="$R/rfdetr-small.engine"
  if [[ "$variant" != baseline ]]; then engine="$R/rfdetr-small-$variant.engine"; fi
  trtexec --loadEngine="$engine" --duration=1 --warmUp=200 > "$E/smoke-$variant.log" 2>&1 || {
    echo "smoke failed for $variant" >&2; exit 1;
  }
  grep -q '=== Performance summary ===' "$E/smoke-$variant.log" || {
    echo "smoke lacks performance summary for $variant" >&2; exit 1;
  }
done

capture_pid=''
telemetry_pid=''
cpu_pid=''
cleanup() {
  local rc=$?
  trap - EXIT
  for pid in "$capture_pid" "$telemetry_pid" "$cpu_pid"; do
    if [[ -n "$pid" ]]; then kill "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
  done
  exit "$rc"
}
trap cleanup EXIT

fallback_capture() {
  local label=$1
  # Fallback only: unlike the firmware recorder, this is a standalone pipeline.
  gst-launch-1.0 -q -e \
    nvarguscamerasrc sensor-id=0 '!' 'video/x-raw(memory:NVMM),width=3840,height=2160,framerate=30/1' '!' \
    nvvidconv '!' 'video/x-raw,format=I420,width=1920,height=1080' '!' \
    queue leaky=downstream max-size-buffers=3 max-size-time=0 max-size-bytes=0 '!' \
    x264enc speed-preset=veryfast bitrate=8000 '!' h264parse '!' mp4mux '!' \
    filesink location="$E/fallback-$label.mp4" \
    nvarguscamerasrc sensor-id=1 '!' 'video/x-raw(memory:NVMM),width=3840,height=2160,framerate=30/1' '!' \
    queue leaky=downstream max-size-buffers=3 '!' fakesink sync=true \
    > "$E/capture-$label.log" 2>&1 &
  capture_pid=$!
  sleep 8
  kill -0 "$capture_pid" || { echo "fallback capture stopped early: $label" >&2; return 1; }
}

# Smoke-check the real firmware load once before idle timing. Recording is
# started only by BLE session commands; if absent, record fallback intent.
sudo -n systemctl start sst-cam-firmware
firmware_ready=false
for ((attempt=0; attempt<6; attempt++)); do
  if systemctl is-active --quiet sst-cam-firmware &&
     journalctl -u sst-cam-firmware --since '35 seconds ago' --no-pager | grep -q 'RecordingService: recording ->' &&
     tr '\0' '\n' < "/proc/$(systemctl show -p MainPID --value sst-cam-firmware)/environ" | grep -qx 'SST_X264_PRESET=veryfast' &&
     tr '\0' '\n' < "/proc/$(systemctl show -p MainPID --value sst-cam-firmware)/environ" | grep -qx 'SST_REC_BITRATE_KBPS=8000'; then
    firmware_ready=true
    break
  fi
  sleep 5
done
if [[ "$firmware_ready" == true ]]; then
  echo 'firmware recording profile ready' > "$E/firmware-smoke.txt"
else
  echo 'firmware recording unavailable within 30 seconds; BLE PushSessionConfig and RECORDING_START required; loaded runs use labelled standalone fallback' > "$E/firmware-smoke.txt"
fi
sudo -n systemctl stop sst-cam-firmware

for mode in idle loaded; do
  for variant in baseline 512-b4 640-b2; do
    engine="$R/rfdetr-small.engine"
    if [[ "$variant" != baseline ]]; then engine="$R/rfdetr-small-$variant.engine"; fi
    label="$mode-$variant"
    capture_pid='' telemetry_pid='' cpu_pid=''
    if [[ "$mode" == loaded ]]; then
      # The normal systemd service starts dual capture, but MP4 recording only
      # starts on a BLE PushSessionConfig + RECORDING_START command. No recording
      # CLI exists. Never call an unverified control path or claim capture-only is
      # the requested load; record the reason and use the authorized fallback.
      if [[ "$firmware_ready" == true ]]; then
        sudo -n systemctl start sst-cam-firmware
        sleep 12
      fi
      # Normal firmware requires an app BLE session before it records. Verify
      # that one exists; otherwise do not pass off capture-only as encode load.
      if [[ "$firmware_ready" == true ]] && systemctl is-active --quiet sst-cam-firmware &&
         journalctl -u sst-cam-firmware --since '10 seconds ago' --no-pager | grep -q 'RecordingService: recording ->' &&
         tr '\0' '\n' < "/proc/$(systemctl show -p MainPID --value sst-cam-firmware)/environ" | grep -qx 'SST_X264_PRESET=veryfast' &&
         tr '\0' '\n' < "/proc/$(systemctl show -p MainPID --value sst-cam-firmware)/environ" | grep -qx 'SST_REC_BITRATE_KBPS=8000'; then
        echo 'firmware service and recorder verified at veryfast/8000' > "$E/load-$label.txt"
      else
        echo 'FALLBACK: firmware recording not active; requires BLE session + RECORDING_START; using standalone dual Argus + veryfast 8000 kbps x264 MP4' > "$E/load-$label.txt"
        sudo -n systemctl stop sst-cam-firmware
        fallback_capture "$label"
      fi
    else
      systemctl is-active --quiet sst-cam-firmware && { echo 'idle requires stopped service' >&2; exit 1; }
      echo 'idle: firmware stopped' > "$E/load-$label.txt"
    fi
    tegrastats --interval 1000 --logfile "$E/tegrastats-$label.log" >/dev/null 2>&1 &
    telemetry_pid=$!
    (while :; do date -u +%FT%TZ; awk '/^Mem(Available|Free):/ {print}' /proc/meminfo; \
      ps -eo pid,comm,%cpu,rss --sort=-%cpu | head -12; sleep 1; done) > "$E/system-$label.log" &
    cpu_pid=$!
    # TensorRT 10.16 includes H2D/D2H by default; --includeDataTransfers is unsupported.
    trtexec --loadEngine="$engine" --duration=130 --warmUp=5000 --percentile=99 \
      > "$E/trtexec-$label.log" 2>&1
    grep -q '=== Performance summary ===' "$E/trtexec-$label.log"
    if [[ "$mode" == loaded ]]; then
      if [[ -n "$capture_pid" ]]; then
        kill -0 "$capture_pid" || { echo "fallback capture stopped during $label" >&2; exit 1; }
      else
        systemctl is-active --quiet sst-cam-firmware || { echo "firmware stopped during $label" >&2; exit 1; }
      fi
    fi
    kill "$telemetry_pid" "$cpu_pid" 2>/dev/null || true
    wait "$telemetry_pid" "$cpu_pid" 2>/dev/null || true
    telemetry_pid='' cpu_pid=''
    if [[ -n "$capture_pid" ]]; then
      kill -INT "$capture_pid" 2>/dev/null || true
      wait "$capture_pid" || { echo "fallback capture failed: $label" >&2; exit 1; }
      capture_pid=''
    fi
    echo "finished $label"
  done
done

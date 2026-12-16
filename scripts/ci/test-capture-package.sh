#!/usr/bin/env bash
set -euo pipefail

# Run after `just build`: the diagnostic factory dlopens from the binary's own directory.
test -s dist/sst_cam_firmware-aarch64
for module in libsst_argus_hardware.so libsst_tensorrt_detector.so; do
  test -s "dist/$module"
  # ELF e_machine 183 (little-endian AArch64) at header offset 18.
  test "$(od -An -tu2 -j18 -N2 "dist/$module" | tr -d '[:space:]')" = 183
done
bash scripts/ci/test-detector-module.sh dist/libsst_argus_hardware.so
bash scripts/ci/test-detector-module.sh dist/libsst_tensorrt_detector.so

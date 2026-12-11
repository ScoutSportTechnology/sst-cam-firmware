#!/usr/bin/env bash
set -euo pipefail
area=${PLAYBOOK_INPUT_AREA:-all}
base=${PLAYBOOK_INPUT_BASE:-development}
case "$area" in firmware|tools|vision|docs|all) ;; *) printf '{"summary":"Unknown check area: %s"}\n' "$area"; exit 1 ;; esac
case "$base" in development|main|release/*) ;; *) printf '{"summary":"Invalid base branch"}\n'; exit 1 ;; esac
fail() { printf '{"summary":"%s"}\n' "$1"; exit 1; }
git fetch -q origin "$base" || fail "Cannot fetch origin/$base; retry when network is available"
paths=$(git diff --name-only "origin/$base...HEAD" --)
if ! printf '%s\n' "$paths" | grep -Eq '^(src|tests|tools|scripts|cmake|compiler-image|deploy|proto|conan|\.devcontainer|\.github/workflows)/|^(justfile|CMakeLists.txt|CMakePresets.json|conanfile.py|conan.lock)$'; then
  printf '{"summary":"Documentation-only diff; CI path filter skips build checks"}\n'
  exit 0
fi
export BASE="origin/$base" BASE_REF="$base" CI=true
if [ "$area" = docs ]; then
  fail "Docs area includes CI-triggering paths; choose firmware, tools, vision or all"
fi
if [ "$area" = firmware ] || [ "$area" = tools ] || [ "$area" = vision ] || [ "$area" = all ]; then
  timeout 3600 just ci || fail "Full just ci failed or timed out; inspect lint/compile/test output"
fi
if [ "$area" = tools ] || [ "$area" = vision ] || [ "$area" = all ]; then
  timeout 300 env PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover -s tools/vision -p 'test_*.py' -v || fail "Vision Python tests failed or timed out"
  image="ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler@$(tr -d '[:space:]' < compiler-image/DIGEST)"
  timeout 900 docker run --rm --user root -v "$PWD":/workspace -w /workspace -e CI=true -e QEMU_LD_PREFIX=/l4t/targetfs "$image" bash -lc 'bash scripts/ci/test-detector-module.sh build/test/bin/libsst_tensorrt_detector.so && bash scripts/ci/test-detector-module.sh build/test/bin/libsst_detector_still.so' || fail "QEMU RTLD_NOW detector load checks failed or timed out"
fi
printf '{"summary":"Checks passed for %s"}\n' "$area"

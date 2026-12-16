#!/usr/bin/env bash
# Verify the cross-built detector can be loaded before spending a Jetson session.
set -euo pipefail

module="${1:-build/test/bin/libsst_tensorrt_detector.so}"
sysroot=/l4t/targetfs
cuda="$sysroot/usr/local/cuda-13.2"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if [ ! -s "$module" ]; then
  echo "detector module missing: $module" >&2
  exit 1
fi

# Both module types must resolve their own application symbols. Argus imports
# NVIDIA/EGL symbols beyond the detector-specific external allowlist.
symbols=$(nm -D -u "$module" | c++filt)
if printf '%s\n' "$symbols" | grep -E 'sst::|__aarch64_'; then
  echo 'module has unresolved internal/AArch64 atomic symbols' >&2
  exit 1
fi
if [[ "$module" != *libsst_argus_hardware.so ]] &&
   printf '%s\n' "$symbols" | grep -vE '^ *[Uw] (std::|typeinfo for std::|VTT for std::|vtable for std::|vtable for __cxxabiv1::|operator (new|delete)|_ITM_|_Unwind_|__|abort@|createInferRuntime_INTERNAL|cu[A-Z]|cuda[A-Z]|expf@|fflush@|fprintf@|memcpy@|memmove@|memset@|memcmp@|strcmp@|nvrtc[A-Z]|stderr@|strlen@|cv::|_ZN2cv|_ZT[ISV]N2cv)'; then
  echo 'detector module has an unexpected external symbol' >&2
  exit 1
fi

cat > "$tmp/loader.c" <<'EOF'
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
int main(int argc, char **argv) {
    if (argc != 3) return 2;
    char path[4096];
    ssize_t count = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (count < 0 || (size_t)count >= sizeof(path) - 1) return 2;
    path[count] = 0;
    char *slash = strrchr(path, '/');
    if (!slash) return 2;
    strcpy(slash + 1, argv[1]);
    void *handle = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!handle) { fprintf(stderr, "%s\n", dlerror()); return 1; }
    if (!dlsym(handle, argv[2])) { fprintf(stderr, "factory missing: %s\n", argv[2]); return 1; }
    puts("packaged module dlopen and factory OK");
    return dlclose(handle) != 0;
}
EOF
"${CROSS_CC:-aarch64-linux-gnu-gcc-13}" --sysroot="$sysroot" \
  -o "$tmp/loader" "$tmp/loader.c" -ldl
# The image lacks the Jetson's real libcuda.so.1. This stub checks relocation,
# not GPU execution; the hardware smoke test remains mandatory.
ln -s "$cuda/targets/sbsa-linux/lib/stubs/libcuda.so" "$tmp/libcuda.so.1"
case "$(basename "$module")" in
  libsst_argus_hardware.so) factory=CreateArgusHardware ;;
  libsst_detector_still.so) factory=RunTensorRtStill ;;
  libsst_tensorrt_detector.so) factory=CreateTensorRtDetector ;;
  *) echo "unknown module: $module" >&2; exit 1 ;;
esac
cp "$module" "$tmp/$(basename "$module")"
QEMU_LD_PREFIX="$sysroot" \
  LD_LIBRARY_PATH="$tmp:$cuda/lib64:$sysroot/usr/lib/aarch64-linux-gnu:$sysroot/usr/lib/aarch64-linux-gnu/tegra" \
  qemu-aarch64-static "$tmp/loader" "$(basename "$module")" "$factory"

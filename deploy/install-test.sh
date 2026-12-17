#!/usr/bin/env bash
# =============================================================================
# Tests for deploy/install.sh — guards the RUNTIME_DEPS contract that the binary
# needs at load time. The class of bug this prevents: a system library the build
# links (present in the sysroot) but absent from a base JetPack flash, so the
# deployed binary fails with "error while loading shared libraries" (exit 127).
#
# No device / apt / network required — these are static contract checks that run
# in CI's `ci-scripts` job alongside shellcheck.
#
# Run: deploy/install-test.sh   (exit 0 = all pass)
# =============================================================================
set -uo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "${SCRIPT_DIR}/.." && pwd)"
INSTALL_SH="${SCRIPT_DIR}/install.sh"
SYSROOT_URLS="${REPO_ROOT}/compiler-image/sysroot/noble-deb-urls.txt"

pass=0
fail=0

ok()   { pass=$((pass + 1)); }
bad()  { fail=$((fail + 1)); printf '  FAIL: %s\n' "$1"; }

# Extract the RUNTIME_DEPS=( ... ) array contents from install.sh as words.
runtime_deps() {
  sed -nE '/^RUNTIME_DEPS=\(/,/\)/p' "$INSTALL_SH" \
    | tr '\n' ' ' \
    | sed -E 's/.*RUNTIME_DEPS=\(//; s/\).*//'
}

read -r -a DEPS <<<"$(runtime_deps)"

# 1. The list is non-empty (an empty list silently reintroduces the original bug).
if [ "${#DEPS[@]}" -gt 0 ]; then ok; else bad "RUNTIME_DEPS is empty"; fi

# 2. The two known device-absent runtime packages are present.
for required in libsdbus-c++1 libgstrtspserver-1.0-0; do
  found="no"
  for d in "${DEPS[@]}"; do [ "$d" = "$required" ] && found="yes"; done
  if [ "$found" = "yes" ]; then ok; else bad "RUNTIME_DEPS missing '$required'"; fi
done

# 3. Drift guard: every RUNTIME_DEPS entry must correspond to a package the build
#    sysroot actually pulls in (so the list can't name a phantom package, and a
#    sysroot rename trips this test). noble-deb-urls.txt URL-encodes '++' as
#    '%2b%2b'; the filename is "<pkg>_<version>_<arch>.deb".
if [ -f "$SYSROOT_URLS" ]; then
  for d in "${DEPS[@]}"; do
    enc="${d//+/%2b}"           # libsdbus-c++1 -> libsdbus-c%2b%2b1
    if grep -qiE "/${enc}_[0-9]" "$SYSROOT_URLS"; then
      ok
    else
      bad "RUNTIME_DEPS entry '$d' not found in sysroot manifest (drift?)"
    fi
  done
else
  bad "sysroot manifest not found: $SYSROOT_URLS"
fi

# 4. install.sh wires the preflight check in before the service is stopped — the
#    line ordering that makes the gate protective rather than cosmetic.
# grep patterns are literal source text, not strings to expand:
# shellcheck disable=SC2016
preflight_ln="$(grep -n 'check_runtime_libs "\$new_bin"' "$INSTALL_SH" | head -n1 | cut -d: -f1)"
# shellcheck disable=SC2016
stop_ln="$(grep -n 'Stopping ${SERVICE}' "$INSTALL_SH" | head -n1 | cut -d: -f1)"
if [ -n "$preflight_ln" ] && [ -n "$stop_ln" ] && [ "$preflight_ln" -lt "$stop_ln" ]; then
  ok
else
  bad "preflight check_runtime_libs must run before the service is stopped"
fi

# 5. Config-dir provisioning: the firmware self-writes default JSON on first boot
#    as the non-root service user, so install.sh must create CONFIG_DIR and own
#    it to that user. Without this the service crash-loops on a fresh device.
config_dir="$(sed -nE 's/^CONFIG_DIR="([^"]+)".*/\1/p' "$INSTALL_SH" | head -n1)"
if [ -n "$config_dir" ]; then ok; else bad "CONFIG_DIR not defined in install.sh"; fi
# shellcheck disable=SC2016
if grep -q 'mkdir -p "$CONFIG_DIR"' "$INSTALL_SH"; then ok; else bad "install.sh must mkdir CONFIG_DIR"; fi
# the SST config subtree must be chowned to the service user (string-built path ok)
# shellcheck disable=SC2016
if grep -qE 'chown -R "\$\{SERVICE_USER\}:\$\{SERVICE_USER\}" "/etc/sst"' "$INSTALL_SH"; then
  ok
else
  bad "install.sh must chown the /etc/sst config subtree to SERVICE_USER"
fi

# 5b. Data-dir provisioning: the firmware writes recordings under /var/lib/sst/cam/*
#     as the non-root service user; install.sh must create + own the data root, or
#     fs::space() telemetry reports 0 bytes free on a fresh device.
data_dir="$(sed -nE 's/^DATA_DIR="([^"]+)".*/\1/p' "$INSTALL_SH" | head -n1)"
if [ -n "$data_dir" ]; then ok; else bad "DATA_DIR not defined in install.sh"; fi
# shellcheck disable=SC2016
if grep -q 'mkdir -p "$DATA_DIR"' "$INSTALL_SH"; then ok; else bad "install.sh must mkdir DATA_DIR"; fi
# shellcheck disable=SC2016
if grep -qE 'chown -R "\$\{SERVICE_USER\}:\$\{SERVICE_USER\}" "/var/lib/sst"' "$INSTALL_SH"; then
  ok
else
  bad "install.sh must chown the /var/lib/sst data subtree to SERVICE_USER"
fi

# 6. Drift guard: install.sh CONFIG_DIR must byte-match the compiled-in path in
#    src/main.cpp (kConfigDir) — a mismatch silently reintroduces this bug
#    (firmware reads one path, install.sh provisions another).
MAIN_CPP="${REPO_ROOT}/src/main.cpp"
if [ -f "$MAIN_CPP" ]; then
  main_dir="$(sed -nE 's/.*kConfigDir *= *"([^"]+)".*/\1/p' "$MAIN_CPP" | head -n1)"
  if [ -n "$main_dir" ] && [ "$main_dir" = "$config_dir" ]; then
    ok
  else
    bad "CONFIG_DIR ('$config_dir') != src/main.cpp kConfigDir ('$main_dir')"
  fi
else
  bad "src/main.cpp not found: $MAIN_CPP"
fi

STA_SCRIPT_SANDBOX="$(mktemp -d)"
sed -n '/# --- sta-dhcp-script:begin/,/# --- sta-dhcp-script:end/p' "$INSTALL_SH" >"${STA_SCRIPT_SANDBOX}/install-sta"
if [ -s "${STA_SCRIPT_SANDBOX}/install-sta" ]; then
  mkdir -p "${STA_SCRIPT_SANDBOX}/bin" "${STA_SCRIPT_SANDBOX}/hooks"
  STA_SCRIPT_PATH="${STA_SCRIPT_SANDBOX}/bin/sst-sta-dhclient-script"
  STA_HOOK_DIR="${STA_SCRIPT_SANDBOX}/hooks"
  # shellcheck disable=SC2034
  STA_IFACE=wlP1p1s0
  : >"$STA_SCRIPT_PATH"
  (
    # shellcheck source=/dev/null
    . "${STA_SCRIPT_SANDBOX}/install-sta"
    install_sta_dhcp_script
    install_sta_dhcp_script
  )
  hook="${STA_HOOK_DIR}/sst-cam-sta"
  if [ -f "$hook" ] && [ "$(stat -c '%U:%G %a' "$hook")" = 'root:root 644' ] &&
     [ ! -e "$STA_SCRIPT_PATH" ]; then
    ok
  else
    bad 'STA hook must be root:root 0644 and obsolete wrapper removed on repeated install'
  fi
  # shellcheck disable=SC2016
  printf '#!/bin/sh\nprintf "%%s\\n" "$*" >>"$SST_STA_IP_LOG"\n' >"${STA_SCRIPT_SANDBOX}/bin/ip"
  chmod +x "${STA_SCRIPT_SANDBOX}/bin/ip"
  for iface in wlP1p1s0 enP8p1s0 p2p-wlP1p1s0-0; do
    : >"${STA_SCRIPT_SANDBOX}/ip.log"
    PATH="${STA_SCRIPT_SANDBOX}/bin:${PATH}" SST_STA_IP_LOG="${STA_SCRIPT_SANDBOX}/ip.log" \
      interface="$iface" reason=BOUND new_ip_address=10.10.1.148 new_subnet_mask=24 \
      sh -c '. "$1"; ip -4 addr add 10.10.1.148/24 dev "$2"' sh "$hook" "$iface"
    expected="-4 addr add 10.10.1.148/24 dev ${iface}"
    [ "$iface" = wlP1p1s0 ] && expected="${expected} metric 600"
    if [ "$(<"${STA_SCRIPT_SANDBOX}/ip.log")" = "$expected" ]; then
      ok
    else
      bad "STA hook altered wrong interface or missed metric for $iface"
    fi
  done
else
  bad 'STA DHCP hook installer not found'
fi
rm -rf "$STA_SCRIPT_SANDBOX"

# 7. GPU/CUDA access: install.sh must add the service user to the 'render' group.
#    The capture pipeline runs CUDA (nvvidconv/NvBufSurface) in the firmware's own
#    process; without render the non-root service gets cudaErrorNotSupported
#    (status=801) and captures zero frames.
if grep -qE 'video render' "$INSTALL_SH"; then ok; else bad "install.sh must grant SERVICE_USER the render group (GPU/CUDA)"; fi

# 7b. WiFi access: install.sh must add the service user to 'netdev' for the
#     wpa_supplicant control socket; without it WiFi-Direct fails with EACCES.
if grep -qE 'video render netdev' "$INSTALL_SH"; then ok; else bad "install.sh must grant SERVICE_USER the netdev group (wpa_supplicant)"; fi

# 7c. Process model: the firmware owns every network adapter (Ethernet + WiFi
#     radio NM-unmanaged, direct ip/dhclient, writes /etc/resolv.conf), so the
#     unit runs as root — no CAP_NET_* juggling. Assert root and that the old
#     ambient-capability lines are gone (the security bound is U7's LAN-only bind
#     + egress-only uplink firewall, not confinement).
if grep -qE '^User=root' "$INSTALL_SH"; then ok; else bad "embedded_unit must run as User=root"; fi
if grep -qE '^Group=root' "$INSTALL_SH"; then ok; else bad "embedded_unit must run as Group=root"; fi
if grep -qE 'AmbientCapabilities=|CapabilityBoundingSet=' "$INSTALL_SH"; then
  bad "embedded_unit must NOT set AmbientCapabilities/CapabilityBoundingSet under the root process model"
else
  ok
fi

# 8. Camera overlay provisioning: an idempotent, fdtoverlay-based merge that wires
#    the bootloader via an FDT line, merging from a captured pristine base DTB so
#    switching overlays never stacks one tree onto another.
if grep -q 'ensure_camera_overlay()' "$INSTALL_SH"; then ok; else bad "install.sh must define ensure_camera_overlay"; fi
if grep -q 'fdtoverlay -i' "$INSTALL_SH"; then ok; else bad "ensure_camera_overlay must merge via fdtoverlay"; fi
if grep -q 'sst-cam-base.dtb' "$INSTALL_SH"; then ok; else bad "ensure_camera_overlay must merge from a captured pristine base DTB"; fi

# 9. NOT pinned to one camera: the overlay must be configurable + skippable.
if grep -q -- '--no-camera' "$INSTALL_SH" && grep -q -- '--camera-overlay' "$INSTALL_SH"; then
  ok
else
  bad "install.sh must expose --camera-overlay/--no-camera (configurable, not pinned)"
fi
if grep -q 'SST_CAMERA_OVERLAY' "$INSTALL_SH"; then ok; else bad "install.sh must honour the SST_CAMERA_OVERLAY override"; fi

# 10. A camera overlay needs a reboot; install.sh must surface that on EVERY exit
#     (the no-op and success paths both exit 0 early) via the EXIT trap.
if grep -q 'trap print_pending_actions EXIT' "$INSTALL_SH"; then ok; else bad "install.sh must announce the pending reboot on every exit path"; fi

# 11. Journald drop-in for persistent logs: install.sh must install a drop-in
#     at /etc/systemd/journald.conf.d/90-sst-cam.conf with Storage=persistent,
#     SyncIntervalSec=10, SystemMaxUse=500M, and apply it via systemd-tmpfiles
#     + systemctl restart systemd-journald.
if grep -q 'JOURNALD_DROPIN_PATH' "$INSTALL_SH"; then ok; else bad "install.sh must define JOURNALD_DROPIN_PATH"; fi
if grep -q 'embedded_journald_dropin()' "$INSTALL_SH"; then ok; else bad "install.sh must define embedded_journald_dropin"; fi
if grep -q 'ensure_journald_dropin()' "$INSTALL_SH"; then ok; else bad "install.sh must define ensure_journald_dropin"; fi
if grep -q 'Storage=persistent' "$INSTALL_SH"; then ok; else bad "journald drop-in must set Storage=persistent"; fi
if grep -q 'SyncIntervalSec=10' "$INSTALL_SH"; then ok; else bad "journald drop-in must set SyncIntervalSec=10"; fi
if grep -q 'SystemMaxUse=500M' "$INSTALL_SH"; then ok; else bad "journald drop-in must set SystemMaxUse=500M"; fi
if grep -q 'systemd-tmpfiles --create --prefix /var/log/journal' "$INSTALL_SH"; then ok; else bad "install.sh must run systemd-tmpfiles for /var/log/journal"; fi
if grep -q 'systemctl restart systemd-journald' "$INSTALL_SH"; then ok; else bad "install.sh must restart systemd-journald"; fi
if grep -qE '^[[:space:]]*ensure_journald_dropin$' "$INSTALL_SH"; then ok; else bad "install.sh must call ensure_journald_dropin during setup"; fi

# 12. Device-identity provisioning: install.sh must give each unit a UNIQUE BLE
#     name. The firmware renders `sst-cam-NNNN` from device.json's serial_number;
#     its built-in default is the placeholder "00000000", so every un-provisioned
#     unit collides on `sst-cam-0000`. install.sh writes device.json with a unique
#     serial BEFORE first boot, and must NEVER clobber an existing one (mirrors the
#     firmware's EnsureDefault never-clobber rule → stable identity across re-runs).

# 11a. Static contract: the provisioning function exists and is wired into setup.
if grep -q 'ensure_device_identity()' "$INSTALL_SH"; then ok; else bad "install.sh must define ensure_device_identity"; fi
if grep -qE '^[[:space:]]*ensure_device_identity$' "$INSTALL_SH"; then ok; else bad "install.sh must call ensure_device_identity during setup"; fi
# shellcheck disable=SC2016
if grep -q 'DEVICE_JSON="${CONFIG_DIR}/device.json"' "$INSTALL_SH"; then ok; else bad "install.sh must target CONFIG_DIR/device.json (the firmware read path)"; fi
# the new device.json must be chowned to the service user (string-built path ok)
# shellcheck disable=SC2016
if grep -qE 'chown "\$\{SERVICE_USER\}:\$\{SERVICE_USER\}" "\$DEVICE_JSON"' "$INSTALL_SH"; then
  ok
else
  bad "install.sh must chown the provisioned device.json to SERVICE_USER"
fi

# 11b. Behavioural: extract generate_serial + ensure_device_identity from install.sh
#      and run them against a throwaway CONFIG_DIR (no root / device / network).
#      Verifies a fresh install writes a NON-placeholder serial and that a re-run
#      leaves an already-provisioned serial unchanged.
IDENTITY_SANDBOX="$(mktemp -d)"
trap 'rm -rf "$IDENTITY_SANDBOX"' EXIT
# Pull the function definitions out of install.sh so we can exercise the real
# logic in isolation. Extract the sentinel-bracketed region (a column-0 '}' inside
# the device.json here-doc makes a brace-based range unsafe).
sed -n '/# --- device-identity:begin/,/# --- device-identity:end/p' \
  "$INSTALL_SH" > "${IDENTITY_SANDBOX}/identity.sh"

serial_first=""
serial_second=""
if [ -s "${IDENTITY_SANDBOX}/identity.sh" ]; then
  # Run in a subshell: stub the globals the functions read, point DEVICE_JSON at
  # the sandbox, no-op the logger and chown, then drive a fresh install + re-run.
  read -r serial_first serial_second < <(
    CONFIG_DIR="${IDENTITY_SANDBOX}/config"
    DEVICE_JSON="${CONFIG_DIR}/device.json"
    # SERVICE_USER / log / chown are read by the sourced install.sh functions, not
    # by this harness directly — shellcheck can't see across the `.` so silence it.
    # shellcheck disable=SC2034
    SERVICE_USER="nobody"
    mkdir -p "$CONFIG_DIR"
    # SC2317: invoked indirectly by the sourced install.sh (across `.`).
    # shellcheck disable=SC2329,SC2317
    log()   { :; }
    # shellcheck disable=SC2329,SC2317
    chown() { :; }            # no privileges in the test harness
    # shellcheck source=/dev/null
    . "${IDENTITY_SANDBOX}/identity.sh"
    ensure_device_identity >/dev/null 2>&1
    s1="$(sed -nE 's/.*"serial_number":[[:space:]]*"([^"]+)".*/\1/p' "$DEVICE_JSON" | head -n1)"
    ensure_device_identity >/dev/null 2>&1          # re-run: must NOT clobber
    s2="$(sed -nE 's/.*"serial_number":[[:space:]]*"([^"]+)".*/\1/p' "$DEVICE_JSON" | head -n1)"
    printf '%s %s\n' "$s1" "$s2"
  )
else
  bad "could not extract generate_serial/ensure_device_identity from install.sh"
fi

# Fresh install wrote a serial at all.
if [ -n "$serial_first" ]; then ok; else bad "fresh install did not write a serial_number to device.json"; fi
# Fresh serial is NOT the firmware placeholder (the whole point of the fix).
if [ -n "$serial_first" ] && [ "$serial_first" != "00000000" ]; then
  ok
else
  bad "fresh install wrote the placeholder serial '$serial_first' (BLE name would collide on sst-cam-0000)"
fi
# Re-running install.sh must NOT change an already-provisioned serial.
if [ -n "$serial_first" ] && [ "$serial_first" = "$serial_second" ]; then
  ok
else
  bad "re-run changed the serial ('$serial_first' -> '$serial_second'); identity must be stable"
fi

# 11c. The provisioned serial must match what the firmware default schema declares
#      as the placeholder, so the test's "non-placeholder" assertion can't drift
#      from the real default. Read the placeholder straight from config-defaults.hpp.
DEFAULTS_HPP="${REPO_ROOT}/src/app/config/services/config_loader/config-defaults.hpp"
if [ -f "$DEFAULTS_HPP" ]; then
  placeholder="$(sed -nE 's/.*"serial_number":[[:space:]]*"([^"]+)".*/\1/p' "$DEFAULTS_HPP" | head -n1)"
  if [ -n "$placeholder" ] && [ "$serial_first" != "$placeholder" ]; then
    ok
  else
    bad "provisioned serial '$serial_first' equals the firmware placeholder '$placeholder' from config-defaults.hpp"
  fi
else
  bad "config-defaults.hpp not found: $DEFAULTS_HPP"
fi

# 11d. Self-healing: a device.json carrying the firmware PLACEHOLDER serial
#      "00000000" (written by the firmware's first-boot default before install.sh
#      ran) must be REPLACED with a unique serial — otherwise an already-booted
#      unit stays stuck on sst-cam-0000. A real serial must still be left alone
#      (covered by 11b's re-run check).
serial_replaced=""
if [ -s "${IDENTITY_SANDBOX}/identity.sh" ]; then
  serial_replaced="$(
    CONFIG_DIR="${IDENTITY_SANDBOX}/ph"
    DEVICE_JSON="${CONFIG_DIR}/device.json"
    # shellcheck disable=SC2034
    SERVICE_USER="nobody"
    mkdir -p "$CONFIG_DIR"
    printf '{"serial_number": "00000000"}\n' > "$DEVICE_JSON"   # firmware default
    # SC2317: invoked indirectly by the sourced install.sh (across `.`).
    # shellcheck disable=SC2329,SC2317
    log()   { :; }
    # shellcheck disable=SC2329,SC2317
    chown() { :; }
    # shellcheck source=/dev/null
    . "${IDENTITY_SANDBOX}/identity.sh"
    ensure_device_identity >/dev/null 2>&1
    sed -nE 's/.*"serial_number":[[:space:]]*"([^"]+)".*/\1/p' "$DEVICE_JSON" | head -n1
  )"
fi
if [ -n "$serial_replaced" ] && [ "$serial_replaced" != "00000000" ]; then
  ok
else
  bad "placeholder serial '00000000' was not replaced (still '$serial_replaced'); booted units stay sst-cam-0000"
fi

# 13. Local-binary install path (the local validation loop): install.sh must
#     accept --binary, install a local file WITHOUT touching GitHub, and still
#     run the shared aarch64-ELF guard so a host build can't be installed.
if grep -q -- '--binary' "$INSTALL_SH"; then ok; else bad "install.sh must expose --binary for the local install loop"; fi
# shellcheck disable=SC2016
if grep -q 'if \[ -n "\$LOCAL_BINARY" \]; then' "$INSTALL_SH"; then
  ok
else
  bad "install.sh must branch on LOCAL_BINARY to skip the GitHub download"
fi
# The ELF/aarch64 validation must live OUTSIDE the download branch so it guards
# the --binary path too (rejecting an x86_64 host build).
if grep -q 'ELF\*aarch64' "$INSTALL_SH"; then ok; else bad "install.sh must keep the aarch64-ELF guard for both install paths"; fi

# A pre-sidecar release remains installable, while a partial sidecar release
# must be rejected before stopping the running service.
SIDECAR_SANDBOX="$(mktemp -d)"
trap 'rm -rf "$IDENTITY_SANDBOX" "$SIDECAR_SANDBOX"' EXIT
sed -n '/# --- release-sidecars:begin/,/# --- release-sidecars:end/p' "$INSTALL_SH" > "$SIDECAR_SANDBOX/sidecars.sh"
if [ -s "$SIDECAR_SANDBOX/sidecars.sh" ] && command -v jq >/dev/null; then
  for assets in '[]' '[{"name":"libsst_argus_hardware.so"}]' \
    '[{"name":"libsst_argus_hardware.so"},{"name":"libsst_tensorrt_detector.so"}]'; do
    count=$(
      # Sourced installer function consumes these fixture variables.
      # shellcheck disable=SC2034
      LOCAL_BINARY=""
      # shellcheck disable=SC2034
      resolved_tag="fixture"
      # shellcheck disable=SC2034
      release_json=$(jq -n --argjson assets "$assets" '{assets:$assets}')
      # shellcheck disable=SC2317,SC2329
      die() { exit 9; }
      # shellcheck source=/dev/null
      . "$SIDECAR_SANDBOX/sidecars.sh"
      select_release_sidecars
      printf '%s\n' "${#MODULES[@]}"
    ) 2>/dev/null || count=failed
    case "$assets:$count" in
      '[]:0'|'[{"name":"libsst_argus_hardware.so"},{"name":"libsst_tensorrt_detector.so"}]:2') ok ;;
      '[{"name":"libsst_argus_hardware.so"}]:failed') ok ;;
      *) bad "unexpected release sidecar selection: $assets -> $count" ;;
    esac
  done
elif [ ! -s "$SIDECAR_SANDBOX/sidecars.sh" ]; then
  bad 'installer must select sidecars by complete release asset set'
fi

# Exercise the real release staging block with GitHub-shaped metadata: digests
# belong to the release body, not to individual asset objects. The payloads
# stay local; no service or network command is invoked.
sed -n '/# --- stage-sidecars:begin/,/# --- stage-sidecars:end/p' "$INSTALL_SH" > "$SIDECAR_SANDBOX/stage.sh"
if [ -s "$SIDECAR_SANDBOX/stage.sh" ] && command -v jq >/dev/null; then
  printf 'argus module bytes\n' > "$SIDECAR_SANDBOX/libsst_argus_hardware.so"
  printf 'detector module bytes\n' > "$SIDECAR_SANDBOX/libsst_tensorrt_detector.so"
  argus_sha="$(sha256sum "$SIDECAR_SANDBOX/libsst_argus_hardware.so" | awk '{print $1}')"
  detector_sha="$(sha256sum "$SIDECAR_SANDBOX/libsst_tensorrt_detector.so" | awk '{print $1}')"
  release_body="$(printf 'sha256: %064d  sst_cam_firmware-v0.1.0-aarch64\nsha256: %s  libsst_argus_hardware.so\nsha256: %s  libsst_tensorrt_detector.so\n' 0 "$argus_sha" "$detector_sha")"
  release_fixture="$(jq -n --arg body "$release_body" --arg dir "$SIDECAR_SANDBOX" '{tag_name:"v0.1.0",body:$body,assets:[{name:"sst_cam_firmware-v0.1.0-aarch64",browser_download_url:($dir + "/binary")},{name:"libsst_argus_hardware.so",browser_download_url:($dir + "/libsst_argus_hardware.so")},{name:"libsst_tensorrt_detector.so",browser_download_url:($dir + "/libsst_tensorrt_detector.so")}]}')"
  for corrupt in none argus detector missing-argus missing-detector; do
    fixture="$release_fixture"
    case "$corrupt" in
      argus) fixture="${fixture//$argus_sha/$(printf '%064d' 1)}" ;;
      detector) fixture="${fixture//$detector_sha/$(printf '%064d' 1)}" ;;
      missing-argus) fixture="${fixture//$argus_sha/}" ;;
      missing-detector) fixture="${fixture//$detector_sha/}" ;;
    esac
    stopped="$SIDECAR_SANDBOX/stopped-$corrupt"
    rc=0
    (
      LOCAL_BINARY=""
      resolved_tag=v0.1.0
      release_json="$fixture"
      TMP_DIR="$SIDECAR_SANDBOX/staged-$corrupt"
      mkdir -p "$TMP_DIR"
      # shellcheck disable=SC2317,SC2329
      die() { exit 9; }
      # shellcheck disable=SC2317,SC2329
      curl() { cp "${@: -1}" "$3"; }
      # shellcheck disable=SC2317,SC2329
      file() { printf 'ELF 64-bit LSB shared object, ARM aarch64\n'; }
      # shellcheck source=/dev/null
      . "$SIDECAR_SANDBOX/sidecars.sh"
      select_release_sidecars
      # shellcheck source=/dev/null
      . "$SIDECAR_SANDBOX/stage.sh"
      : > "$stopped" # represents reaching the later service-stop phase
    ) 2>/dev/null || rc=$?
    if [ "$corrupt" = none ]; then
      if [ "$rc" -eq 0 ] && [ -f "$stopped" ] &&
         cmp -s "$SIDECAR_SANDBOX/libsst_argus_hardware.so" "$SIDECAR_SANDBOX/staged-none/libsst_argus_hardware.so" &&
         cmp -s "$SIDECAR_SANDBOX/libsst_tensorrt_detector.so" "$SIDECAR_SANDBOX/staged-none/libsst_tensorrt_detector.so"; then
        ok
      else
        bad 'release with both body digests must stage both matching sidecars'
      fi
    elif [ "$rc" -eq 9 ] && [ ! -e "$stopped" ]; then
      ok
    else
      bad "$corrupt digest mismatch must fail before service stop"
    fi
  done
  # Historical binary-only releases must still reach the service phase without
  # requiring either sidecar or a sidecar digest.
  rc=0
  (
    # shellcheck disable=SC2034
    LOCAL_BINARY=""
    # shellcheck disable=SC2034
    resolved_tag=v0.0.1
    # shellcheck disable=SC2034
    release_json='{"tag_name":"v0.0.1","body":"","assets":[{"name":"sst_cam_firmware-v0.0.1-aarch64","browser_download_url":"https://example.invalid/binary"}]}'
    TMP_DIR="$SIDECAR_SANDBOX/staged-old"
    mkdir -p "$TMP_DIR"
    # shellcheck disable=SC2317,SC2329
    die() { exit 9; }
    # shellcheck source=/dev/null
    . "$SIDECAR_SANDBOX/sidecars.sh"
    select_release_sidecars
    # shellcheck source=/dev/null
    . "$SIDECAR_SANDBOX/stage.sh"
    [ "${#MODULES[@]}" -eq 0 ]
  ) || rc=$?
  if [ "$rc" -eq 0 ]; then ok; else bad 'historical binary-only release must not require sidecars'; fi
  stage_ln="$(grep -n '# --- stage-sidecars:end' "$INSTALL_SH" | head -n1 | cut -d: -f1)"
  if [ -n "$stage_ln" ] && [ -n "$stop_ln" ] && [ "$stage_ln" -lt "$stop_ln" ]; then
    ok
  else
    bad 'sidecar staging and verification must precede service stop'
  fi
elif [ ! -s "$SIDECAR_SANDBOX/stage.sh" ]; then
  bad 'installer sidecar staging block not found'
else
  printf '  SKIP: sidecar release staging requires jq (run this test on the host)\n'
fi

BOOT_SANDBOX="$(mktemp -d)"
trap 'rm -rf "$IDENTITY_SANDBOX" "$BOOT_SANDBOX" "$SIDECAR_SANDBOX"' EXIT
sed -n '/# --- firmware-class:begin/,/# --- firmware-class:end/p' "$INSTALL_SH" > "${BOOT_SANDBOX}/firmware-class.sh"
if [ -s "${BOOT_SANDBOX}/firmware-class.sh" ]; then
  check_boot_path() {
    local name="$1" input="$2" expected="$3" expect_backup="$4" expect_rc="$5"
    local conf="${BOOT_SANDBOX}/${name}.conf" rc=0
    if [ "$input" != absent ]; then printf '%s' "$input" > "$conf"; fi
    local before_mtime=""
    if [ "$name" = already-correct ]; then touch -d '2001-01-01 UTC' "$conf"; fi
    if [ "$input" != absent ]; then before_mtime="$(stat -c %y "$conf")"; fi
    (
      # shellcheck disable=SC2034
      EXTLINUX_CONF="$conf"
      # shellcheck disable=SC2034
      REBOOT_NEEDED=no
      # shellcheck disable=SC2317,SC2329
      log() { :; }
      # shellcheck disable=SC2317,SC2329
      err() { :; }
      # shellcheck disable=SC2317,SC2329
      die() { exit 1; }
      # shellcheck source=/dev/null
      . "${BOOT_SANDBOX}/firmware-class.sh"
      ensure_firmware_class_path
    ) >/dev/null 2>&1 || rc=$?
    if [ "$rc" -ne "$expect_rc" ]; then bad "$name: expected exit $expect_rc, got $rc"; return; fi
    if [ "$input" != absent ] && [ "$(< "$conf")" != "${expected%$'\n'}" ]; then
      bad "$name: unexpected extlinux.conf"; return
    fi
    if [ "$name" = already-correct ] && [ "$(stat -c %y "$conf")" != "$before_mtime" ]; then
      bad "$name: mtime changed on no-op"; return
    fi
    if [ "$expect_backup" = yes ]; then
      if [ ! -f "${conf}.bak-sstcam" ] || [ "$(< "${conf}.bak-sstcam")" != "${input%$'\n'}" ]; then
        bad "$name: backup missing or differs from original"; return
      fi
    elif [ -e "${conf}.bak-sstcam" ]; then
      bad "$name: unexpected backup"; return
    fi
    ok
  }
  base=$'DEFAULT primary\nLABEL primary\n  LINUX /boot/Image\n  INITRD /boot/initrd\n  FDT /boot/camera.dtb\n  APPEND ${cbootargs} rootwait firmware_class.path=/etc/firmware quiet\n'
  fixed=$'DEFAULT primary\nLABEL primary\n  LINUX /boot/Image\n  INITRD /boot/initrd\n  FDT /boot/camera.dtb\n  APPEND ${cbootargs} rootwait firmware_class.path=/usr/lib/firmware quiet\n'
  check_boot_path stock "$base" "$fixed" yes 0
  check_boot_path missing-token "${base/ firmware_class.path=\/etc\/firmware/}" "${fixed/ firmware_class.path=\/usr\/lib\/firmware quiet/ quiet firmware_class.path=\/usr\/lib\/firmware}" yes 0
  check_boot_path already-correct "$fixed" "$fixed" no 0
  duplicate="${base/ quiet/ firmware_class.path=\/etc\/firmware quiet}"
  check_boot_path duplicate "$duplicate" "$duplicate" yes 1
  fallback=$'LABEL orig\n  LINUX /boot/Image\n  INITRD /boot/initrd\n  FDT /boot/old.dtb\n  APPEND rootwait firmware_class.path=/etc/firmware\n'
  check_boot_path fallback "${base}${fallback}" "${fixed}${fallback}" yes 0
  check_boot_path absent absent absent no 0
  check_boot_path missing-default "${base/DEFAULT primary/}" "${base/DEFAULT primary/}" no 0
  check_boot_path missing-append "${base/  APPEND*quiet$'\n'/}" "${base/  APPEND*quiet$'\n'/}" no 0
  malformed="${base}  APPEND rootwait firmware_class.path=/etc/firmware"$'\n'
  check_boot_path malformed "$malformed" "$malformed" yes 1
  unset base fixed fallback malformed duplicate
else
  bad 'installer firmware-class function not extractable'
fi

unit_output="$(bash -c "$(sed -n '/^embedded_unit() {/,/^}/p' "$INSTALL_SH"); embedded_unit")"
for unit in "$unit_output" "$(< "${SCRIPT_DIR}/sst-cam-firmware.service")"; do
  if grep -q '^User=root$' <<<"$unit"; then ok; else bad "firmware service must run as root for network/time operations"; fi
  for setting in 'Type=notify' 'WatchdogSec=60' 'TimeoutStartSec=120' 'Restart=on-failure' \
    'After=.*bluetooth.service' 'After=.*nvargus-daemon.service' \
    'After=.*network-pre.target' 'Wants=.*bluetooth.service' \
    'Wants=.*nvargus-daemon.service' 'Wants=.*network-pre.target'; do
    if grep -qE "^${setting}( |$)" <<<"$unit"; then ok; else bad "unit missing ${setting}"; fi
  done
done
if [ "$unit_output" = "$(sed -n '/^\[Unit\]/,$p' "${SCRIPT_DIR}/sst-cam-firmware.service")" ]; then
  ok
else
  bad "installer embedded unit differs from deploy/sst-cam-firmware.service"
fi

BT_SANDBOX="$(mktemp -d)"
trap 'rm -rf "$IDENTITY_SANDBOX" "$BOOT_SANDBOX" "$BT_SANDBOX" "$SIDECAR_SANDBOX"' EXIT
sed -n '/# --- bt-recovery:begin/,/# --- bt-recovery:end/p' "$INSTALL_SH" > "$BT_SANDBOX/install-bt"
if [ -s "$BT_SANDBOX/install-bt" ]; then
  if (
    # shellcheck disable=SC2034
    BT_RECOVER_PATH="$BT_SANDBOX/libexec/sst-bt-recover"
    # shellcheck disable=SC2034
    BT_RECOVER_UNIT_PATH="$BT_SANDBOX/systemd/sst-bt-recover.service"
    mkdir -p "$BT_SANDBOX/systemd"
    # shellcheck disable=SC2317,SC2329
    log() { :; }
    # shellcheck disable=SC2317,SC2329
    die() { exit 1; }
    # shellcheck disable=SC2317,SC2329
    systemctl() { :; }
    # shellcheck disable=SC2317,SC2329
    systemd-analyze() { :; }
    # shellcheck source=/dev/null
    . "$BT_SANDBOX/install-bt"
    ensure_bt_recovery
    if ! cmp -s "$BT_RECOVER_PATH" "${SCRIPT_DIR}/bt-recover.sh" ||
       ! cmp -s "$BT_RECOVER_UNIT_PATH" "${SCRIPT_DIR}/sst-bt-recover.service" ||
       [ "$(stat -c %a "$BT_RECOVER_PATH")" != 755 ]; then
      exit 1
    fi
    touch -d '2001-01-01 UTC' "$BT_RECOVER_PATH" "$BT_RECOVER_UNIT_PATH"
    ensure_bt_recovery
    [ "$(stat -c %Y "$BT_RECOVER_PATH")" = 978307200 ] || exit 1
    [ "$(stat -c %Y "$BT_RECOVER_UNIT_PATH")" = 978307200 ] || exit 1
    rm "$BT_RECOVER_PATH" "$BT_RECOVER_UNIT_PATH"
    [ ! -e "$BT_RECOVER_PATH" ] && [ ! -e "$BT_RECOVER_UNIT_PATH" ]
  ); then
    ok
  else
    bad 'BT recovery install must match deployed files, be idempotent and removable'
  fi
else
  bad 'installer BT recovery function not extractable'
fi
if bash "${SCRIPT_DIR}/bt-recover-test.sh"; then
  ok
else
  bad 'BT recovery fake sysfs test failed'
fi

printf '\ndeploy/install-test.sh: %d passed, %d failed\n' "$pass" "$fail"
[ "$fail" -eq 0 ]

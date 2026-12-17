# Deploying sst-cam-firmware to a Jetson

Each new GitHub Release carries the cross-built binary
`sst_cam_firmware-<tag>-aarch64` (JetPack 7.2 / L4T r39.2) and the
`libsst_argus_hardware.so` and `libsst_tensorrt_detector.so` runtime modules.
Their individual SHA-256 lines are recorded in the release notes. Older releases
without either module remain installable; a release with only one module or
missing/mismatched module digests is rejected before stopping the service. The
installer
(`deploy/install.sh`) lives only here in the repo — the single source of truth —
and is run straight from the repo at the tag you're installing (the exact command
is printed in every release's notes). A release is either a **beta**
`vX.Y.Z-beta.N` (cut on `release/X.Y.Z` for on-device sign-off) or a **stable**
`vX.Y.Z` (the SHA-256-verified beta binary promoted to `main` unchanged). See
`AGENTS.md` / `docs/ci/` for the ladder.

---

## Local validation loop (no release, no tag)

Before pushing — and minting an alpha/beta tag just to get a binary on the
device — install a **locally cross-built** binary straight to a Jetson. Tags then
mark *validated* builds, not test attempts; CI stays the authoritative gate on
PR/merge.

```bash
# One command from the host: cross-build (in the devcontainer) → scp → install.
just deploy-firmware user@jetson.local
just deploy-firmware jetson.local --no-camera     # extra install.sh flags pass through
```

Or by hand:

```bash
just build  # binary + Argus/TensorRT modules → dist/
scp dist/sst_cam_firmware-aarch64 dist/libsst_argus_hardware.so dist/libsst_tensorrt_detector.so deploy/install.sh user@jetson:/tmp/
ssh -t user@jetson "sudo bash /tmp/install.sh --binary /tmp/sst_cam_firmware-aarch64"
```

`--binary <path>` skips the GitHub release resolve/download entirely and feeds the
local file through the **same** path as a real install: the aarch64-ELF guard (an
accidental x86_64 host build is rejected), the JetPack-platform guard, the atomic
swap with backup, and rollback-on-failure. Both module files must be in the same
directory as the local binary; the installer checks and installs them beside the
executable. `--version` is ignored; `--sha256`, if given, is checked against the
local binary. Requires `ssh`/`scp` on the host and key-based access to the device.

The default `manual` mode remains GStreamer-backed. Set
`"pipeline_mode": "hybrid_fuse"` in `/etc/sst/cam/config/device.json` and provide
an explicit `SST_DETECTOR_ENGINE` path in the firmware service environment to
select paired Argus capture and TensorRT inference. The installer places both checked sidecars
beside the executable but does not provide the engine. An absent/unloadable engine
fails startup rather than falling back to manual. Offline module-load checks do
not validate a TensorRT engine or camera hardware.
For an operator-only 10-minute dual-camera diagnostic, stop the service
(to release both sensors) and run the following manually:

```bash
SST_ENABLE_ARGUS_DIAGNOSTIC=1 /opt/sst-cam/bin/sst_cam_firmware --capture-diagnostic
```

For a short convergence start, add `SST_ARGUS_DIAGNOSTIC_START=dark` (1 ms,
minimum gains) or `bright` (8.333 ms, maximum gains), and
`SST_ARGUS_DIAGNOSTIC_SECONDS=30`. The duration defaults to 600 seconds and is
bounded to 1–600; the diagnostic gate is still required. For the lit workshop
AE test only, `SST_ARGUS_DIAGNOSTIC_TARGET=0.30` selects a 0.30 luma target;
without this explicit override, production and diagnostic capture use 0.45.
The 0.45 production target still needs a separate daylight check.

The command prints per-camera fps, inferred sensor-timestamp drops/gaps,
paired count, ring drops/depth, skew p99,
MemAvailable (KiB), and requested controls versus applied sensor metadata.
It exits nonzero if no pairs were captured. Restart the service afterwards.

---

## Install / update — one command

On the Jetson (must be on **JetPack 7.2 / L4T r39.2**), pull the installer from the
repo at the tag and run it. The **first run sets everything up automatically**
(creates the `sst-cam` system user, `/opt/sst-cam`, and the systemd unit) — no
manual steps. (This exact line is also in each release's notes — copy it from there.)

```bash
# install a specific release (replace the tag)
curl -fsSL https://raw.githubusercontent.com/ScoutSportTechnology/sst-cam-firmware/v0.1.0-beta.3/deploy/install.sh \
  | sudo bash -s -- --version v0.1.0-beta.3
```

If the repo is checked out on the device, `sudo deploy/install.sh --version <tag>`
is equivalent. To pin by digest instead of tag, add `--sha256 <hex>` (it finds the
matching release and verifies the download); a repo clone is easiest for that.

Watch it run:

```bash
journalctl -u sst-cam-firmware -f
systemctl status sst-cam-firmware
```

---

## What `install.sh` does

0. **One-time setup (idempotent)** — creates the `sst-cam` user, `/opt/sst-cam/bin`,
   installs + enables the systemd unit, installs a **headless Xorg** unit, and
   defaults the boot target to `multi-user.target` if any are missing. Re-running
   is safe. Skip with `--no-setup`.
   - **Bluetooth boot recovery.** Installs `/usr/local/libexec/sst-bt-recover` and
     `sst-bt-recover.service`, ordered after `bluetooth.service` but not blocking
     firmware startup. It waits up to 20 seconds for a controller reported by
     `btmgmt` or `hciconfig` with a real address, then, only
     if still absent, rebinds the `13d3:3549` USB Bluetooth interface bound to
     `rtk_btusb` or `btusb` (or a sole BT USB interface on other hardware),
     up to twice with a 20-second check after each rebind. All decisions
     appear in `journalctl -b -u sst-bt-recover -o short-monotonic`; exhausted
     attempts leave boot degraded and firmware continues its own BLE retry.
     To remove: `sudo systemctl disable --now sst-bt-recover.service` and remove
     `/etc/systemd/system/sst-bt-recover.service` and
     `/usr/local/libexec/sst-bt-recover`, then `sudo systemctl daemon-reload`.
     Re-running the installer restores the unit.
   - **Headless boot (GPU kept alive).** The camera is a headless appliance, so
     setup drops the GNOME desktop to reclaim **~1.6 GB RAM** for the encode/AI
     budget. It does NOT just `set-default multi-user.target` — that alone breaks
     the pipeline on JP7.2 (the NVIDIA stack won't init: `NvRmGpuLibOpen failed` /
     `Cuda status=100` / `EGL failed to initialize` → firmware core-dumps).
     Instead it installs `xorg-headless.service` — a **bare Xorg** (stock Tegra
     `xorg.conf`, `AllowEmptyInitialConfiguration`, no monitor needed) that only
     initialises the GPU/EGL, with `nvargus-daemon` ordered after it. Cameras +
     `nvvidconv`/VIC work; no desktop loads. Validated on-metal. Revert:
     `sudo systemctl set-default graphical.target && sudo systemctl disable xorg-headless.service && sudo reboot`.
1. **Resolves the release** by `--version <tag>` or `--sha256 <hex>` (default `latest`).
2. **Fails early** (before stopping the service) on a bad download, a non-aarch64
   ELF, a **platform mismatch** (a JetPack-7.2 binary on a non-r39 flash), or a
   **sha256** that disagrees with the digest recorded in the release notes.
   - **GPU boot path.** The installer sets `firmware_class.path=/usr/lib/firmware`
     only in the DEFAULT label's APPEND in `/boot/extlinux/extlinux.conf`. Other
     labels stay untouched. Changes take effect on the **next boot**; restore
     `/boot/extlinux/extlinux.conf.bak-sstcam` to roll back.
3. **No-op** only if the installed binary matches its sha256 and every selected
   sidecar matches the staged copy; a changed module is installed even when the
   binary is unchanged.
4. Stops the service, **atomically** swaps in the new binary and selected
   sidecars (keeps `.bak` copies), then restarts.
5. **Rolls back** to the backup if the new binary fails to become active.

### Options & environment

| Flag / env | Effect |
|---|---|
| `--version vX.Y.Z` | Install a specific release tag. |
| `--sha256 <hex>` | Install the release whose recorded binary digest matches (and verify the download against it). |
| `--no-setup` | Skip the one-time setup check. |
| `GITHUB_TOKEN` | Optional; lifts the 60 req/hr GitHub API rate limit only (sent on metadata requests, never on the asset download). |
| `SST_SKIP_PLATFORM_CHECK=1` | Bypass the JetPack-7.2 device guard. |

### Device requirements

`curl`, `jq`, `file`, `sha256sum`, `systemctl` on PATH (`sudo apt-get install -y jq`
if missing). Hardware access (cameras, GPIO, NVENC, BlueZ) may need extra group
membership / udev rules for the `sst-cam` user — `install.sh` adds it to `video`
when that group exists, but do **not** run the service as root.

The firmware reads its config from `/etc/sst/cam/config/*.json`; without config
and connected cameras the service will start then exit — that is expected until
the device is fully provisioned.

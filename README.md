# SST Cam Firmware

**On-device firmware for the SST Cam — an open-source AI-assisted sports camera (work in progress).**

This repository contains the firmware and runtime stack that runs directly on the camera hardware (NVIDIA Jetson Orin Nano). It speaks the shared [`sst-cam-proto`](https://github.com/ScoutSportTechnology/sst-cam-proto) wire contract to the [mobile app](https://github.com/ScoutSportTechnology/sst-cam-app) over BLE (control) and WiFi Direct (preview + downloads).

---

## Roadmap

System-wide arc — this repo's slice marked per phase. Module-level detail in
[Module status](#module-status) below.

| Phase | Theme | Firmware status |
| ----- | ----- | --------------- |
| 1 | **Contract & scaffolding** — wire spec, dev container, hardware bring-up | ✅ done |
| 2 | **Connect & control** — BLE/WiFi modules, command handling, telemetry | ✅ done |
| 3 | **Capture & transfer** — dual-camera capture, buffers, recording, preview | 🚧 default manual GStreamer path and selectable paired direct-capture path wired; hardware validation remains |
| 4 | **Intelligence** — AI tracking, physics, camera/crop decision | 🚧 detector/tracker/director wired in `hybrid_fuse`; calibration, detector polish and ball trajectory remain |
| 5 | **Broadcast** — overlays, streaming output | 🚧 streaming and overlay adapters built; live integration remains under validation |

---

## ⚠️ Development Requirements

This project currently targets only one platform:

- NVIDIA Jetson Orin Nano
- JetPack 7.2
- L4T r39.2 (Ubuntu 24.04)

Development is done exclusively via the **Dev Container** in this repo, which cross-compiles for aarch64 from an x86_64 host. Native on-device builds are not supported.

1. Install the **Dev Containers** VSCode extension (`ms-vscode-remote.remote-containers`).
2. Open the repo and run **Dev Containers: Reopen in Container**.
3. Once inside the container, configure and build with the `debug` preset (see AGENTS.md for the full preset list).

Raspberry Pi 5 support has been dropped. All development efforts are focused entirely on Jetson.

---

## Hardware Platform

Current hardware configuration:

- NVIDIA Jetson Orin Nano
- Dual IMX477 HQ cameras
- Planned microphone integration with dual MAX4466 modules

The Raspberry Pi 5 + dual IMX708 prototype phase is complete and no longer supported.

---

## Language & Architecture

The project originally started in Python for rapid prototyping and hardware bring-up.

It has been fully rewritten in modern C++ for:

- Deterministic performance
- Lower latency
- Explicit memory control
- Long-term maintainability on embedded systems

The Python implementation is deprecated and no longer maintained.

---

## Pipeline

Long-term intended flow (the current selectable paths are described below):

```text
       per-camera (×2)                                       shared            chosen frame only        parallel        outputs
─────────────────────────────────────────────────────  ┌───────────────┐   ┌──────────────────┐   ┌─────────────┐   ┌──────────┐
                                                       │               │   │                  │   │             │   │ storage  │
cam 0 ─► capture ─► preprocess ─► materialize ─► buf ─►│  AI/tracking  │──►│                  │   │             │ ┌►│          │
                                                       │   (per cam)   │   │                  │   │             │ │ └──────────┘
                                                       │       │       │   │  postprocess     │   │             │ │
                                                       │       ▼       │   │  (crop + zoom    │   │  overlay    │ │
                                                       │   physics ────┼──►│   + resize)      │──►│  (banner /  │─┤
                                                       │   (shared)    │   │                  │   │  scoreboard)│ │
                                                       │       │       │   │                  │   │             │ │ ┌──────────┐
                                                       │       ▼       │   │                  │   │             │ └►│          │
cam 1 ─► capture ─► preprocess ─► materialize ─► buf ─►│   decision    │──►│  ─► final buffer │   │             │   │ streaming│
                                                       │ (which cam +  │   │                  │   │             │   │          │
                                                       │  crop rect)   │   │                  │   │             │   └──────────┘
                                                       └───────────────┘   └──────────────────┘   └─────────────┘
```

The default `manual` path runs both GStreamer camera chains, preprocesses and materializes frames, and uses `ManualDecision` plus OpenCV postprocessing. It retains manual camera selection, side-by-side preview and dual-camera raw proxies. The selectable `hybrid_fuse` path pairs direct Argus captures, submits them to the TensorRT detector, feeds geometry/fusion/tracking through `ITracker`/`DomainTracker`, gets a pose through `IDirector`/`DomainDirector`, then uses `IVirtualCameraRenderer`/`CpuVirtualCameraRenderer` to crop the selected camera into the existing recording and streaming sinks. Both paths implement `ILivePipeline` for health and thumbnails; recording stays clean while streaming can receive an overlay. In hybrid mode camera health becomes OK only after a rendered frame reaches both output sinks, and a terminal pipeline failure remains DOWN after the worker stops. Hybrid does not produce raw training proxies or accept manual camera/layout commands.

Select `hybrid_fuse` by setting `"pipeline_mode": "hybrid_fuse"` in `/etc/sst/cam/config/device.json` and provisioning an explicit `SST_DETECTOR_ENGINE` path for the firmware service. Omitting `pipeline_mode` or setting `"manual"` preserves the legacy path; any other value is rejected. Missing or unloadable detector engines do not fall back to manual capture. Hybrid uses approximate, uncalibrated rig geometry and CPU rendering: offline tests do not establish live Jetson throughput or seam quality. Ball-trajectory physics, a look-ahead delay ring and GPU panorama rendering are not present. See [the deployment guide](deploy/README.md) for sidecar packaging.

---

## Module status

Built and working:

- [x] **Config** — JSON device / calibration / storage configs
- [x] **Capture** — GStreamer adapter for dual IMX477
- [x] **Buffer** — `LatestOnlySlot`, `DropOldestRing`, plus a `MaterializeFrame` helper so producers can release the GstBuffer the moment a frame enters a downstream buffer
- [x] **Network / control** — WiFi and Bluetooth BLE modules
- [x] **Processing** — `IPreprocessor` / `IPostprocessor` ports + OpenCV adapter (Grayscale / Binary / RGB AI modes; crop + resize + format-convert post)
- [x] **Pipeline orchestration** — `PipelineOrchestrator` runs default manual dual-camera capture; `VisionLivePipeline` runs selectable paired capture through detector, tracker, director and CPU pose rendering into the existing sinks (offline-verified, not HIL-validated)
- [x] **Storage** — `RecordingService` + GStreamer recorder write MP4s; `DownloadServer` enumerates them and mints TTL tokens
- [x] **Streaming** — `StreamingService` fans out to RTSP app-stream + RTMP adapters
- [x] **Overlay** — cairo renderer + GStreamer compositor + proto→domain mapper; available overlays are composited on the stream branch, recording remains clean
- [x] **Decision / framing** — `ManualDecision` selects the manual view; `DomainDirector` produces a hybrid pose and the CPU renderer selects its source crop
- [x] **AI / tracking foundation** — TensorRT detector and tracker/geometry/fusion adapters are wired; engine provisioning and model accuracy still need work

Not started:

- [ ] **Physics** — ball trajectory estimation beyond approximate panorama projection
- [ ] **Microphone** — MAX4466 dual-mic integration

> No database module exists (no SQLite, no `db/`); recordings are filesystem-enumerated. The Orin Nano has no NVENC — encode is software `x264enc` (see AGENTS.md).

---

## Development Notes

This is a personal project developed solo and iteratively.

- The architecture evolves as hardware, performance constraints, and field testing shape the design
- Expect work-in-progress quality and breaking changes
- Feedback, critiques, and performance insights are welcome

---

## CLI Flags

The binary accepts the following command-line arguments:

| Flag | Description |
|------|-------------|
| `--version` | Print version information (e.g. `sst_cam_firmware v0.1.0-alpha.12 (git 7394384)`) and exit 0 |
| `-h`, `--help` | Print usage and exit 0 |
| *(no arguments)* | Start the firmware (normal systemd behavior) |
| Any unknown argument | Print usage to stderr and exit 2; **never starts the firmware** |

Running `sst_cam_firmware --version` while the systemd service is active will not start a second firmware instance — it prints the version and exits immediately.

---

## Hardware & 3D Parts

Custom 3D-printed parts are used for mounting and assembly.

If you are building your own unit, the STL files can be shared upon request.

---

## Contributing

- Feedback and ideas are welcome
- Code reviews and performance suggestions are appreciated
- If you are experimenting with similar Jetson hardware setups, sharing results is encouraged

---

## Releases & branch model

Development follows the SST branch model `feat/* → development → release/X.Y.Z → main`
with a three-rung release maturity ladder:

- **alpha** (`vX.Y.Z-alpha.N`) — pushed to `development`; the devcontainer
  cross-build + container `ctest` in isolation, no hardware.
- **beta** (`vX.Y.Z-beta.N`) — cut on a `release/X.Y.Z` branch; the aarch64
  binary flashed to a **real Jetson** and tested **with the app**.
- **stable** (`vX.Y.Z`) — promoted on merge to `main`: the verified beta binary
  re-published unchanged (its SHA-256 is checked before promotion).

`ci.yml` runs the `lint`, `compile`, and `test` PR checks; `release.yml` resolves
alpha/beta versions on branch pushes and calls `publish.yml` for the artifact.
On `main`, `release.yml` promotes the last rc only, without rebuilding. The
cross-build runs in the published compiler image
(`ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler`, recipe in
`compiler-image/`, built only when that folder changes) and is pulled by
`tidy`/`test`/the release build — not rebuilt per run; docs/workflow-only PRs skip the heavy
checks (see `AGENTS.md`). Two invariants hold: **`main` runs no failable build**
— it only promotes the already-built beta binary — and **no CI job commits back
to `main`**. The aarch64 binary is published as a GitHub
Release asset, `sst_cam_firmware-<tag>-aarch64`. `deploy/install.sh` installs a
released (stable or beta) binary onto a Jetson. See `AGENTS.md` and `docs/ci/`
for the workflow, ruleset, and version-reset runbooks.

---

## Related repos

- [`sst-cam-app`](https://github.com/ScoutSportTechnology/sst-cam-app) — Flutter companion app (BLE control + WiFi preview)
- [`sst-cam-proto`](https://github.com/ScoutSportTechnology/sst-cam-proto) — shared BLE/WiFi wire contract (consumed as a submodule at `proto/`)
- [`sst-cam-emulator`](https://github.com/ScoutSportTechnology/sst-cam-emulator) — cross-stack bridge to test app ↔ firmware without a Jetson

---

⚽ **Goal:** Build a fully open-source sports camera capable of streaming, tracking, capturing, and broadcasting with overlays — bringing professional-style coverage to any field.

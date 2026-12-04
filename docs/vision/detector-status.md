# Vision P2 detector status (2026-12-03)

Contract and adapters are on [`feat/vision-p2-detector`](https://github.com/ScoutSportTechnology/sst-cam-firmware/tree/feat/vision-p2-detector). JSONL format: [detection-contract.md](detection-contract.md). The `--detector-diagnostic` command is OFF unless `SST_ENABLE_VISION_DETECTOR=1` and `SST_DETECTOR_ENGINE` point to a validated RF-DETR Small engine. Default firmware pipeline is unchanged.

`just ci changed` passed on `90274e9`: lint, cross-compile, 109/109 CTest suites and script tests. First HIL attempt timed out before testing; second built the FP16 engine but the adapter could not load because a static AArch64 atomic symbol was unresolved. The shared module is now linked with static libgcc; cross-build and ELF symbol table confirm it is defined, but **the fix has not yet been tested on Jetson**. The rig was powered OFF after each session. The 10-minute 4K30 + TensorRT target, 15 Hz result cadence, latency p50/p99, skipped-pair count and zero capture drops remain unverified. A third powered session needs explicit user approval (Paseo Q1).

PR into development must wait for the capture branch to merge. Full report (local only): `/root/setup/vision-p2-detector-report.md`.

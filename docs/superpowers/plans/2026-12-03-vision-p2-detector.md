# Vision P2 Detector Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Publish an asynchronous detector contract and validate interchangeable detectors on gated dual-4K capture.

**Architecture:** Domain detection values and app port do not depend on GPU APIs. Adapter-owned runner samples due capture pairs at 15 Hz, publishes results without retaining a ring pair beyond Submit. Default firmware path remains unchanged.

**Tech Stack:** C++20, GoogleTest, nlohmann_json, TensorRT 10.16, Argus capture.

**Spec:** `docs/superpowers/specs/2026-12-03-vision-p2-detector-design.md`

## Global Constraints
- Gate OFF by default; two 3840×2160 cameras, classes person/ball, roles unknown/player/goalkeeper/referee.
- Sensor timestamp and inference latency are nanoseconds; confidence [0,1], target 15 Hz.
- No tracker/director, proto, BLE, default pipeline or infrastructure change beyond step 0.
- Branch push after each milestone; PR only after capture merges; HIL at most two powered sessions.

## Review Focus
- A wrong host at .30 must not trigger power commands; test fake ARP/SSH.
- Busy detector must count skipped pairs without keeping capture buffers; test lifetimes.
- Invalid replay header or set must fail rather than silently classify; test bad JSON.
- Camera 1 coordinates must remain camera 1 source pixels; test box rescaling.
- A stopped asynchronous runner must not call an expired result sink; test shutdown.

---

### Task 1: Harden HIL identity
**Files:** Modify `/root/.config/opencode/skills/jetson-hil/jetson-hil.sh`; backup `.bak-vision-p2-detector`.
- [ ] Verify a non-Jetson ARP neighbor does not produce `on` when SSH key fails.
- [ ] Require exact Jetson MAC for ARP or strict known SSH host key for SSH.
- [ ] Run `bash -n` and status; do not power the rig in this task.

### Task 2: Publish contract
**Files:** Create `src/domain/vision/models/{detection,detection-set}.hpp`, model formatters, `src/app/vision/ports/detector.hpp`, `docs/vision/detection-contract.md`; test `tests/vision/detector-contract-test.cpp`; update CMake test list.
**Interfaces:** `Detection {camera, class, role, box, confidence}`; `DetectionSet {pair_id, sensor_timestamp_ns, source_id, inference_latency_ns, detections}`; `IDetector::Submit(const FramePair&) -> bool` and asynchronous results sink, skip counter.
- [ ] Write failing contract tests for metadata, confidence and camera geometry.
- [ ] Run focused test and observe failure.
- [ ] Implement minimal types, formatter and port; document JSONL schema and ownership.
- [ ] Run focused test; commit and push so tracker can rebase.

### Task 3: Synthetic and replay
**Files:** Create `src/adapters/vision/{synthetic-detector,replay-detector}.{hpp,cpp}`, tests and JSONL fixture; add CMake source/test registration.
- [ ] Write failing deterministic moving-box and replay schema/error tests.
- [ ] Run focused tests to confirm red.
- [ ] Implement adapters with no ring retention and explicit source identity.
- [ ] Run focused tests; commit and push.

### Task 4: TensorRT and capture runner
**Files:** Create `src/adapters/vision/tensorrt-detector.{hpp,cpp}`, `src/app/vision/services/detector-runner.{hpp,cpp}`, gated diagnostic driver and tests; CMake linkage.
- [ ] Write failing tests for 15 Hz cadence, busy skip, pair lifetime, engine shape and RF-DETR box decode.
- [ ] Run focused tests to confirm red.
- [ ] Implement complete FP16 batch-two 512×512 inference path and gate-ON capture integration.
- [ ] Run focused tests; commit and push.

### Task 5: Verification and HIL
**Files:** `docs/vision/` summary and `/root/setup/vision-p2-detector-report.md`.
- [ ] Run `just ci changed` and record timing.
- [ ] Up to two `jetson-hil.sh session -- ...`: 600 s 4K30 real engine, 15 Hz, p50/p99, skips, zero drops; check status OFF after each.
- [ ] Report actual observations, retain outcome to Hindsight bank `sst-cam`, push final milestone; stop NEEDS_REVIEW until capture merges.

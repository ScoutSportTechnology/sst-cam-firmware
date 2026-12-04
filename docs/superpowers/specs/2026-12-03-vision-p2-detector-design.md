# Vision P2 detector design

## Intent and constraints
Supply the tracker with camera-pixel detections from interchangeable asynchronous sources, without changing the default firmware pipeline. Capture pairs are borrowed only during Submit; detection metadata persists without owning capture buffers. The deployment gate remains OFF by default. No tracker/director, BLE/proto, model training or accuracy claim. Run at most two powered Jetson sessions, and do not create a PR until capture is merged.

## Approaches
- **Chosen: independent detector runner over capture's existing gated `DirectCapture::PopDue`**. Keeps existing pipeline untouched and offers synthetic/replay and TensorRT adapters a common port. Test with a gate-ON diagnostic before wider integration.
- Embed inference in capture polling: rejected because slow inference could drop 4K capture frames.
- Add detector to existing legacy orchestrator: rejected because it receives single-camera GStreamer frames, not synchronized Argus pairs.

## Contract and execution
Detection carries camera (0/1), person/ball, unknown/player/goalkeeper/referee, source-pixel x/y/w/h and confidence [0,1]. DetectionSet carries pair ID, pair sensor PTS in ns, source ID, inference latency in ns and detections. A detector accepts a borrowed synchronized pair without blocking; it may skip while busy (count skips) and publishes results asynchronously. Replay uses JSON Lines with one header line `{schema_version,cameras:[{id,width,height}],source,params}` and one DetectionSet per later line. Synthetic output is deterministic by pair identity. TensorRT targets FP16 batch two, 512×512 RF-DETR Small, mapping model outputs back to 3840×2160 camera pixels; accept only validated engine/shape and never silently return empty placeholder results. Existing capture stage samples at 15 Hz behind the gate.

## Safety and acceptance
First harden local HIL identity checks so a non-Jetson host at .30 cannot be reported ON or powered off. Add contract/adapters tests; publish the port as the first branch milestone for the tracker job. Run `just ci changed`; HIL gate-ON 4K30/TensorRT for 600 seconds with p50/p99 latency, 15 Hz detections, skipped pairs and zero capture drops, then check OFF. Record measured failures honestly in the report. Do not delete data or change infrastructure beyond the HIL helper.

---
type: feature
title: Selectable hybrid-fuse live vision pipeline
tags: [vision, pipeline, tracking, capture]
updated: 2026-12-17
resource: [src/main.cpp, src/app/pipeline/services/vision-live/, src/app/vision/ports/, src/adapters/vision/, src/adapters/processing/opencv/cpu-virtual-camera-renderer.cpp, tests/pipeline/vision-live-pipeline.test.cpp]
---

# Selectable hybrid-fuse live vision pipeline

`device.pipeline_mode` selects the firmware's live path. An omitted value or `manual` keeps the existing dual-GStreamer capture, manual camera/layout controls, OpenCV postprocessing, recording, streaming, and raw training proxies. `hybrid_fuse` selects paired direct Argus capture through the TensorRT detector, `ITracker`/`DomainTracker` (rig projection, identity-aware fusion, tracking), `IDirector`/`DomainDirector` (a `VirtualCameraPose`), and `IVirtualCameraRenderer`/`CpuVirtualCameraRenderer` (a pose-driven crop of one source camera). Both paths implement `ILivePipeline` for camera health and thumbnails and feed the existing sinks: recording gets a clean frame, while streaming and the latest thumbnail may include the overlay. `SST_DETECTOR_ENGINE` must name a loadable engine for hybrid; failure does not silently select manual.

The live service validates detector callbacks against bounded submitted pair IDs and sensor timestamps, rejects stale/out-of-order results, and gates callbacks against shutdown. Pair discontinuity or capture stalls reset the tracker/director epoch; delayed inference can still be accepted for its submitted pair. Health remains RECOVERING while a captured pair awaits usable rendered output, becomes OK only after a rendered frame reaches both sinks, and remains DOWN after a terminal failure even when the worker has stopped. Capture/render failure ends the session; repeated rejected renders cannot leave a healthy session with no output. Sensor timestamps carry into rendered frames. Hybrid starts direct capture behind the GPU preflight gate rather than requiring a healthy camera before capture starts; the manual path retains its camera probes. Hybrid leaves unsupported manual camera/layout handlers unregistered and disables dual raw training proxies because its direct capture does not feed those sources.

The seam-fusion decision retains the existing identity-evidence requirement: unproven cross-camera detections remain separate rather than being falsely fused. The renderer is a CPU crop, not a GPU remap or stitched panorama; rig geometry is approximate. Detector accuracy/engine provisioning, calibration, GPU throughput and on-device behavior still need validation. There is no ball-trajectory stage, look-ahead delay ring, or START gate in this path.

See [pipeline operation](../../README.md#pipeline), [deployment and provisioning](../../deploy/README.md), and [offline pipeline cases](../../tests/pipeline/vision-live-pipeline.test.cpp). This entry records playbook run `run_21161b` (including the merged work from `run_350b06`); its PR link is pending the subsequent PR step.

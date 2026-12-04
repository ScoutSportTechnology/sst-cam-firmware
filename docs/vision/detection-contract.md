# Detection contract (v1)

The detector port is `sst::vision::IDetector` in `src/app/vision/ports/detector.hpp`. `Submit(pair_id, pair)` is non-blocking: `true` accepts the pair, `false` skips it and increments `Skipped()`. A callback registered with `SetResults()` receives a `DetectionSet` asynchronously. A detector must finish reading/copying its input before `Submit` returns; it must never retain the pair or its ring-backed surfaces. Stop and drain the adapter before destroying the callback target. The target analysis cadence is 15 Hz (every other 4K30 pair). GPU fence/lifetime integration remains a follow-up; do not submit an unfenced surface to an asynchronous GPU reader.

Each detection records `camera` (0 or 1), `class` (`person` or `ball`), `role` (`unknown`, `player`, `goalkeeper`, `referee`), `box` (`x`, `y`, `w`, `h` in that camera's 3840×2160 sensor pixels), and `confidence` (0 to 1 inclusive). `DetectionSet` records `pair_id` (monotonic within a capture session), `sensor_timestamp_ns` (synchronized pair PTS), `source_id`, `inference_latency_ns`, and `detections` (possibly empty). The replay file is UTF-8 JSON Lines: no envelope array, exactly one record per line.

Line 1 (required header):

```json
{"schema_version":1,"cameras":[{"id":0,"width":3840,"height":2160},{"id":1,"width":3840,"height":2160}],"source":"oracle","params":{}}
```

Subsequent lines (one result per line):

```json
{"pair_id":42,"sensor_timestamp_ns":123456,"source_id":"oracle","inference_latency_ns":900,"detections":[{"camera":0,"class":"person","role":"player","box":{"x":200,"y":300,"w":40,"h":90},"confidence":0.9},{"camera":1,"class":"ball","role":"unknown","box":{"x":3500,"y":1000,"w":15,"h":15},"confidence":0.75}]}
```

Replay is independent of hardware frame storage; adapters match by `pair_id`, and rejected/malformed headers or records must fail clearly rather than silently invent detections. `params` preserves source-specific configuration without changing the shared contract. A detection box must have positive width/height, finite coordinates, and fit the camera's declared dimensions; class/role values and confidence must be validated at the file boundary. No ground-truth accuracy claim is implied by replay or synthetic detections.

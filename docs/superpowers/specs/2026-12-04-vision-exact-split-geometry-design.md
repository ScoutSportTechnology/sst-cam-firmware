# Exact synthetic split geometry and conservative seam association

**Decision:** Raul, 2026-12-04 ~17:25; clarification: even an isolated exact projected-box coincidence stays **two observations**. The known synthetic split supports exact x translation but does not resolve which person owns an exactly coincident observation. Keep hardware's `RigEstimateGeometry` unchanged for later calibrated K/R.

## Intent and limits

Add explicit, validated replay split metadata and a replay-only `ICameraGeometry` adapter that maps x by each camera's declared offset and preserves y. Retain the original ten replay files as historical evidence; regenerate new, separately named inputs with metadata. Use the adapter in the evaluator, not production hardware. Before person tracking, project each observation once and associate opposite-camera candidates one-to-one by Hungarian scoring over projected IoU and center distance, bounded by the adapter's declared reprojection tolerance. Different known roles and competing eligible partners abstain; unmatched observations survive. For a uniquely paired, nonidentical observation, keep the less-clipped view, then higher confidence. For identical projected boxes, keep both. Ball path and director do not change. No raw video or traces in Git, no Jetson or PR.

## Approaches and tradeoffs

1. **Chosen:** replay-specific exact mapping plus conservative geometric matching. Meets Raul's explicit split provenance and abstention rule; cannot fuse identical oracle copies and may not reach identity targets.
2. Hard-code 3660 in the existing rig adapter and widen proximity gates: rejected; hides split provenance and can delete distinct nearby players.
3. Fuse every isolated exact projected pair: rejected by Raul's explicit decision; two genuinely co-located same-role players are observationally indistinguishable from two views of one person.

## Data and interfaces

Replay header v2 `geometry` contains virtual panorama width/height, `cameras` with id, width, height, x/y offset and declared maximum reprojection error in panorama pixels. Generator writes the exact split: width 7500, height 2160, camera offsets (0,0) and (3660,0); dimensions (3840,2160). Parser validates finite nonnegative tolerance, integer bounds, camera count/IDs, coverage and declared source dimensions, rejects malformed v2 geometry rather than silently using estimates. Legacy v1 replay handling remains only where explicitly used by existing tests; new evaluation requires metadata for the synthetic adapter. The geometry port supplies expected reprojection error and camera frame/overlap boundaries to person fusion without hard-coding a 180-pixel band. The real rig adapter retains its existing approximate projection and conservative fusion behavior; don't infer exact calibration for hardware.

## Behavior, tests and acceptance

Test generation/parsing of metadata (including missing, invalid and mismatched geometry), translation of both cameras, one-to-one unambiguous nonidentical association, clipped-view preference, geometry error just inside/outside tolerance, close two-player ambiguity, exact-coincidence abstention, three-player/one-miss seam and crossing the seam in both directions with persistent ID. Preserve ball tests and existing safe abstention regressions. Run test-preset aarch64 and all runnable CI, score both clips on all five inputs (oracle/noisy 5/15/30/untiled RF), compare matched GT and switches to original `e035803` results, update docs/report and external pose crops only if traces change. Targets remain oracle ~0 and noisy 5% <50 with no worse continuity, but this design's exact-coincidence abstention means no guarantee; report failures as NEEDS_REVIEW. Push branch after metadata/adapter milestone, fusion milestone, and final score milestone; Hindsight `sst-cam`, no Jetson or tracker PR.

# AGENTS.md

Guidance for coding agents (any harness) working in this repository.

## Tidy-up (end of every job)
- Before finishing, remove the job's own worktrees, delete its merged or superseded local and remote branches,
  and delete large test artifacts (recordings, binaries, core dumps).
- Never delete anything whose content is not merged into development, contained in another pushed branch, or
  saved under an `archive/<name>` tag. If unsure, ask.
- Keep raw test logs out of development; summaries and reports go to docs/.

## Branch backup (every job)
- Work on the job's own branch. After every milestone, commit locally **and push that branch to origin**, whether or not a PR exists.
- A PR is only the merge request; the pushed branch is the backup. Never leave completed work only in a local worktree.

## Project

SST Cam firmware — C++20 embedded runtime for NVIDIA Jetson Orin Nano (JetPack 7.2 / L4T r39.2 / Ubuntu 24.04). Dual IMX477 cameras, GStreamer pipeline, AI sports tracking. `_old/` contains deprecated Python prototypes; ignore it.

## Build

The **only supported build method is cross-compilation from the Dev Container.** Native on-device builds are not supported.

1. Install the **Dev Containers** extension (`ms-vscode-remote.remote-containers`).
2. Open this repo → **"Reopen in Container"** (or `Dev Containers: Reopen in Container`).
   VSCode pulls the **compiler image** (see below; ~5.2 GB download, ~10.7 GB on disk)
   and adds a thin editor layer on top (clangd, sudo) — a
   couple of minutes, no local sysroot build. Running the aarch64 tests (`ctest`) needs
   **qemu-aarch64 binfmt** on the host: Docker Desktop registers it automatically; on a
   plain Linux Docker host, register it once with
   `docker run --privileged --rm tonistiigi/binfmt --install arm64`.
3. VSCode opens inside the container — cmake, clangd, and CMake Tools all work.
4. Configure + build:

```bash
cmake --preset debug
cmake --build --preset debug

# Release
cmake --preset release
cmake --build --preset release
```

Binary lands in `build/<preset>/bin/sst_cam_firmware`.

### Compiler image

Everything needed to cross-build and test lives in one published image,
`ghcr.io/scoutsporttechnology/sst-cam-firmware-compiler:<tag>`: the JetPack 7.2 /
L4T r39.2 aarch64 sysroot at `/l4t/targetfs` (BSP sample rootfs + noble `-dev` debs +
CUDA 13.2 / cuDNN 9.20 / TensorRT 10.16 / VPI 4.1), Ubuntu's gcc-13 aarch64 cross
toolchain, cmake, ninja, conan (with cross-built Debug/Release/test dependencies
in `/opt/conan-cache`), host protoc, qemu-user-static, just, clang-tidy,
clang-format, shellcheck and ccache. Its recipe is
[compiler-image/](compiler-image/) (Dockerfile + `sysroot/` scripts) and its tag is
[compiler-image/VERSION](compiler-image/VERSION):
`jetpack_<JetPack>-jetson_r<L4T>-v<n>` (e.g. `jetpack_7.2-jetson_r39.2-v1`), also
pushed as `:latest`.

- Only `.github/workflows/compiler-image.yml` builds it, on any push that changes
  `compiler-image/`, `conanfile.py`, `conan.lock`, or `conan/profiles/` (or by hand).
  Tags are immutable: bump `VERSION` (`v<n>`, or the JetPack/L4T part when moving
  the BSP) whenever any of these inputs changes. Both the publisher and CI check
  the published recipe hash; a stale tag fails until the new image is published.
- `.devcontainer/Dockerfile` is `FROM` that tag plus editor tooling only. Bump its
  `FROM` together with `VERSION`; CI's `image` job fails if they differ or if the tag
  is not published yet (re-run it once `compiler-image` is green).
- CI's `lint`/`compile`/`test` and release `publish` pull the same tag and run in it.

### Headless build (agents / CI-less local verify)

The build does **not** require the VSCode UI. The **`devcontainer` CLI** drives the
same container from a plain terminal — an agent or a script can
cross-build without opening VSCode. This is the supported way to verify a change
compiles before pushing when no Jetson is attached:

```bash
# Bring the container up (first run pulls the compiler image)
devcontainer up --workspace-folder .

# Cross-build inside it (release; swap for debug/test as needed)
devcontainer exec --workspace-folder . bash -lc 'cmake --preset release && cmake --build --preset release'
```

`compile_commands.json` and the binary land in `build/<preset>/` on the host as
usual (the workspace is bind-mounted). Clangd/IDE diagnostics on the **host** are
meaningless — there is no sysroot outside the container, so "file not found" /
"undeclared identifier" noise is expected; trust the in-container `cmake --build`.
A clean `cmake --build --preset release` is the real "does it compile" gate.

## Tests

Tests are off by default. Use the `test` preset (sets `SST_ENABLE_TESTS=ON` and pulls GTest via Conan):

```bash
cmake --preset test
cmake --build --preset test
ctest --preset test

# Run single test binary directly for faster iteration
./build/test/bin/sst_cam_firmware_tests --gtest_filter="ConfigLoaderTest.*"
```

**Compilation is the first test.** Before declaring any change done, run `cmake --build --preset debug` (or `--preset test`) and ensure it builds clean. If you cannot make the binary build, you have not finished. Do not hand work back as done while the tree is broken.

**Tests are isolated.** Container-runnable cases are batched by GoogleTest suite in CTest, so cases in one suite share a process; each still needs its own temp storage and cleanup. A test for module X must spawn its own dependencies (config, GStreamer pipeline, temp storage dir, …), not reach into the app's wiring or borrow state from another test. A recording-service test writes to its own per-test temp directory and enumerates that, never a shared one. No fixtures bleeding through, no "the previous test left this file in place." Each test must be runnable in any order, alone, repeatedly.

Tests must verify behaviour end-to-end at the **module** boundary: feed real inputs through the public port and assert the real outputs (a file on disk, a row in DB, a frame on a loopback socket). Mocks are for things outside the module (network endpoints, hardware that isn't on the test machine), not for the module's own collaborators.

**Hardware-bound tests are still written and committed**, even though they can't pass in the dev container. Tests that need IMX477 sensors, BlueZ on a real D-Bus, or wpa_supplicant against real radio belong in the same `tests/` tree, labeled `hardware` in CTest. `just test` runs all container-runnable tests in parallel with `-LE hardware`; `just test-device` runs the hardware tests on a real Jetson. Do not suppress hardware tests with `#ifdef` or leave them untested.

## Standard recipes

Use `just up` to check the pinned compiler image, then `just lint` (full-tree formatting, clang-tidy, shellcheck, floor-NOLINT and proto pin), `just fmt` (auto-fix), `just compile` (incremental debug build), `just test` (parallel container-runnable tests), `just test-device` (on Jetson), and `just build` (release binary in `dist/`). `just ci` runs lint, compile and test; `just clean` and `just shell` remain available. Recipes run inside the compiler image when invoked from the host. Agent jobs run `just ci` before opening a PR (playbook runs run only the tests for what they changed; GitHub CI runs the full suite); `just lint changed` is a faster local iteration check, not the full gate.

## Local fast loop (shared caches)

The `_run` target mounts `sst-ccache` at `/root/.ccache` for compiler hits
across worktrees. Conan packages for all three presets are baked into the pinned
image at `/opt/conan-cache`; local and CI containers use that same image. The
first configure uses `flock` on `/opt/conan-cache/.cmake_configure.lock` to
serialize Conan cache writes between concurrent worktrees; CI caches ccache
separately for compile and test, scoped by branch and image tag. Builds and tests
remain parallel.

**Recipes:**

- `just test <filter>` — optional CTest regex matched against full `Suite.Case` names before grouping into suite processes. Example: `just test NmcliCommandTest` runs the suite; `just test 'NmcliCommandTest.SpecificCase'` runs that case only. No filter = full suite. Failed cases are named in CTest's `--output-on-failure` log; `just test <case>` reruns one case. Hardware cases remain separately labeled CTests.
- `just ci changed` — fast gate for a one-file change: runs `lint changed` in parallel with `compile`, then `test`. The full gate is still `just ci` (no argument).

**Clearing ccache:** `docker volume rm sst-ccache` (run on the host).

## Linting & formatting

```bash
# Format (Google style, defined in .clang-format)
clang-format -i src/**/*.cpp src/**/*.hpp

# Tidy (checks defined in .clang-tidy — bugprone, performance, modernize, readability, google-*)
# clang-tidy is noble's v18 (JetPack 7.2 / Ubuntu 24.04). The enforced check set
# + the warning baseline are version-locked; treat a version bump as a deliberate,
# re-triaged change. Cross-toolchain flags live in scripts/tidy-args.sh.
clang-tidy -p build/test src/path/to/file.cpp
```

`compile_commands.json` is exported automatically to `build/<preset>/` and symlinked by clangd.

### Auto-fix before you push

`tidy` is a **hard CI gate** (clang-tidy with `WarningsAsErrors`), and CI is
verify-only — it never writes fixes back to your branch. Correct fixable
findings **dev-side**, inside the devcontainer, before pushing:

```bash
scripts/fix.sh          # clang-format + clang-tidy --fix on STAGED C/C++ only
scripts/fix.sh --all    # the whole src/ + tests/ tree (bulk cleanup)
```

`scripts/fix.sh` and the CI tidy runner (`scripts/ci/tidy-run.sh`) both source
`scripts/tidy-args.sh`, so their cross flags can never drift. `--fix` corrects only checks that ship
fixits; the noisy blockers (`magic-numbers`, `easily-swappable-parameters`,
`cognitive-complexity`, `branch-clone`) have no fixit and stay reported for you
to resolve by hand.

Enable the pre-commit hook once per clone (run inside the devcontainer):

```bash
git config core.hooksPath .githooks
```

It runs `scripts/fix.sh` on staged C/C++ files and re-stages what it rewrote.

## Running CI locally with act

On rs-vm-37, `~/.actrc` maps `ubuntu-latest` and `ubuntu-24.04` to
`catthehacker/ubuntu:act-24.04` with `--bind`, `--pull=false`, and
`--container-daemon-socket /var/run/docker.sock`. Docker must be running and
qemu arm64 binfmt available. In a worktree, bind the Git common directory too:

```bash
# pr-event.json must contain a real pull_request.number and base.ref=development.
common=$(git rev-parse --path-format=absolute --git-common-dir)
act pull_request -W .github/workflows/ci.yml -j compile -e /path/to/pr-event.json \
  -a rsantamaria01 -s GITHUB_TOKEN="$(gh auth token)" \
  --container-options "-v ${common}:${common}:ro" --rm
# Repeat with -j lint to exercise the lint aggregator and its compile dependency.
```

`changes` queries GitHub for the event's real PR number; use a PR that changes
code or workflow files, otherwise `compile` is skipped. As tested on rs-vm-37,
GHCR responds `403 Forbidden` to the `image` job's `buildx imagetools inspect`
even with the CLI token, so dependent jobs stop before compilation. A local
cached compiler image does not bypass that remote check. Use `just ci` against
the cached pinned image to check code, `act -n -W .github/workflows/ci.yml` for
workflow structure, and GitHub Actions for the end-to-end job until GHCR access
works. `act` is a workflow debugging tool, not a replacement for `just ci` or
hardware tests. Never store a token in `.actrc` or an event file.

## CI/CD & releasing

PR-gated, Conventional-Commit driven. The cross-build runs **inside the published compiler image** (see "Compiler image" above) — pulled, never rebuilt per job. Same Git Flow model in all three sst-cam repos (proto, firmware, app); **levels are tags, not branches**:

| Branch | Lives | Receives | Tag minted |
|---|---|---|---|
| `development` | long, default | `feat/*`, `fix/*` PRs | `vX.Y.Z-alpha.N` on each releasable merge |
| `release/X.Y.Z` | until X.Y.Z ships | cut from `development` at feature freeze, then `fix/*` PRs only | `vX.Y.Z-beta.N`; `vX.Y.Z-rc.N` once promoted to rc |
| `main` | long | only `release/X.Y.Z` (and `hotfix/*`) | `vX.Y.Z` by promotion, no rebuild |
| `feat/*`, `fix/*`, `chore/*`, `ci/*`, `docs/*`, `hotfix/*` | short, deleted after merge | | |

- **alpha** — construction: compiler-image cross-build + container `ctest` in isolation (no hardware).
- **beta** — feature freeze for X.Y.Z; fixes only.
- **rc** — after the hardware test (flash a real Jetson, test end to end with the app): dispatch `release.yml` with `to: rc` on `release/X.Y.Z` to re-tag the newest beta as `vX.Y.Z-rc.1` on the **same commit**; later merges mint `rc.N`.
- **stable** — merging `release/X.Y.Z → main` promotes the last rc to `vX.Y.Z`: same commit, same binary bytes (SHA-256 verified), renamed.
- **hotfix** — `hotfix/X.Y.Z+1` from `main` → PR to `main` → `vX.Y.(Z+1)` → PR `main → development`.

Version math and publishing live in the shared actions of [`ScoutSportTechnology/.github`](https://github.com/ScoutSportTechnology/.github) (`docs/release-actions.md` there), pinned `@v1.1.0`: `resolve-version` (alpha base = max(Conventional-Commit bump from the last stable, **release floor** `X.(Y+1).0` while a `release/X.Y.Z` with beta/rc tags is open); breaking bumps the minor while the major is 0; `1.0.0` is cut on purpose with dispatch `bump: major`), `publish-release` (draft → upload → publish, records `sha256: <hex>  <asset>`), `promote` (beta → rc.1, last rc → stable).

Four product workflows separate PR checks from publishing:

- `.github/workflows/ci.yml` (name `ci`) — PRs into `development`, `release/**`, or `main`, plus manual dispatch. Required jobs are `lint`, `compile`, `test`. On development/release PRs, `lint` runs full-tree format, clang-tidy, shellcheck, floor-NOLINT and proto pin checks; `compile` builds debug; `test` builds and runs all container-runnable tests in parallel under qemu. `changes` skips expensive jobs on docs-only PRs. On `main` PRs, `lint` runs and `test` checks its result without a rebuild; `compile` is skipped.
- `.github/workflows/release.yml` (name `release`) — on pushes to `development` and `release/**`, resolves the next alpha/beta (or rc after promotion), then calls `publish.yml`. On `main` pushes, promotes the latest rc to stable with SHA-256 verification and no rebuild. Dispatch with `to: rc` on `release/X.Y.Z` after hardware sign-off.
- `.github/workflows/publish.yml` (name `publish`) — reusable via `workflow_call` from `release.yml` or manual re-publish; runs `just build` inside the pinned compiler image and publishes `sst_cam_firmware-<tag>-aarch64` with its digest and install notes.
- `.github/workflows/compiler-image.yml` — builds/publishes the compiler image (see above).

**Compiler image in CI.** `ci.yml` checks that `compiler-image/VERSION` matches `.devcontainer/Dockerfile` and the image is published; its build jobs pull the pinned version, never `:latest`. `publish.yml` uses that image too. Only `compiler-image.yml` (push/dispatch, never `pull_request`) has `packages: write`. The full-tree `just lint` gate uses `scripts/ci/tidy-run.sh` and `.clang-tidy` with `WarningsAsErrors: '*'`; the floor-NOLINT guard remains enforced. Auto-fix locally with `just fmt` before pushing. The tidy selection logic has a host-side self-test (`scripts/ci/test-tidy-run.sh`) run by `just test`.

Default `GITHUB_TOKEN` only — no PAT/App. The "Release Tags" ruleset permits creating compliant semver tags. Ruleset + version-reset runbooks live in [docs/ci/](docs/ci/).

**Two non-negotiables:** (1) `main` runs **no failable build/publish job** — it only promotes the already-built, digest-verified beta binary. (2) No CI job pushes a commit back to `main`.

### Branch + commit + tag rules
- Flow: `feat/* → development → release/X.Y.Z → main` (Git Flow; levels are tags). `development` is the default integration branch; `release/X.Y.Z` is cut from it at feature freeze and takes fixes only; `main` holds only promoted code. One release branch at a time, same name in proto/firmware/app. Maintenance branches `chore/*`, `ci/*`, and `docs/*` also PR into `development`; they do not mint alpha tags.
- `development` / `release/**`: PR + green `lint`/`compile`/`test` to merge. `main`: PR + 1 approval + green `lint`/`compile`/`test` (the `compile` job is skipped on `main`) + **no direct push** (admin/hotfix bypass).
- Tags `v*` are immutable semver (no delete/move/force-push), including `-alpha.N` / `-beta.N` / `-rc.N` prereleases; only workflows create them.
- Use Conventional Commits. The **squash-merge subject** drives the alpha bump (shared `resolve-version` action) — a docs/chore-only subject mints no alpha. Breaking is `type(scope)!:` or a `BREAKING CHANGE:` footer; while the major is 0 it bumps the minor.
- `proto/` must pin a commit **merged** into the proto branch with the same name as the PR base (`just lint` checks it).
- **Never push releasable commits directly to `development` or `release/**` — always land them via a PR merged on github.com.** A release tag is a lightweight ref, so its **"Verified" badge mirrors the target commit's signature**: github.com web-flow-signs PR squash/merge commits automatically, but a locally-authored direct push is `unsigned` → the `-alpha.N`/`-beta.N` cut from it has **no Verified badge** (this is exactly how `beta.8` lost it). If a local hotfix is genuinely unavoidable, sign it (`git commit -S`, SSH/GPG key registered on GitHub) so it still verifies. The badge is commit provenance, not binary integrity (that's the `sha256:` hand-off) — but a missing badge means a release commit bypassed PR review. See [docs/ci/release-commit-signing.md](docs/ci/release-commit-signing.md).

### Releasing
- Alpha: merge a `feat:`/`fix:`/… PR into `development` → `release.yml` calls `publish.yml` to cut `vX.Y.Z-alpha.N` with the aarch64 binary. Override: `gh workflow run release.yml --ref development -f version=v0.2.0` (or `-f bump=minor`; `-f bump=major` is how `1.0.0` is cut).
- Beta (feature freeze): cut `release/X.Y.Z` from `development` through the GitHub API — the **same X.Y.Z in proto, firmware and app** → `vX.Y.Z-beta.1`; fixes by `fix/*` PR into the branch → `beta.N`.
- rc (hardware sign-off): flash the newest beta on a real Jetson and test end to end with the app; when it passes, run `gh workflow run release.yml --ref release/X.Y.Z -f to=rc` in each repo → `rc.1`; later fixes → `rc.N`.
- Stable: open the `release/X.Y.Z → main` PR (1 approval); on merge, `release.yml` tags `vX.Y.Z` and copies the verified rc binary — no rebuild. Afterward delete `release/X.Y.Z` and PR `main → development`. Release-branch creation, promotion and merging follow the shared `sst-cam-git-flow` skill; the `sst-cam-ci` skill link is pending a workspace PR.
- The compiler-image build is heavy (~35 min, ~7.6 GB of NVIDIA downloads) and can flake on hosted runners — re-run with `gh run rerun <id> --failed`.
- Install/update on a Jetson: `deploy/install.sh` installs a **released** (stable, rc or beta) binary (see `deploy/README.md`). It ensures `firmware_class.path=/usr/lib/firmware` in the DEFAULT boot label; the change takes effect on the next boot and the previous extlinux.conf is backed up as `.bak-sstcam`. It also installs a bounded Bluetooth controller recovery oneshot that does not delay firmware boot.

### Debugging on device

**Read firmware logs across a reboot (persistent journald):**
```bash
# Previous boot (-1), short-monotonic time (works across wall-clock jumps)
journalctl -b -1 -o short-monotonic -u sst-cam-firmware --no-pager

# Current boot (-0), short-monotonic
journalctl -b 0 -o short-monotonic -u sst-cam-firmware --no-pager

# Live follow
journalctl -f -u sst-cam-firmware -o short-monotonic
```

The `short-monotonic` format prints timestamps as seconds since boot, so they remain meaningful even when the wall clock jumps at NTP sync. The `-b -1` flag reads the previous boot's journal (requires persistent journald, configured by `deploy/install.sh`).

**Check NTP sync state:**
```bash
timedatectl show -p NTPSynchronized
```

## Release lifecycle

```
development:   alpha.1 → alpha.2 → alpha.3
                                     │ cut release/0.1.0 (feature freeze)
release/0.1.0:                       └► beta.1 → beta.2 ─► release.yml to=rc ─► rc.1 → rc.2
                                                         (hardware OK)          │ merge → main
main:                                                                           └► v0.1.0
```

- With no stable tag yet, a `feat:` yields base `0.1.0` (pre-1.0: a breaking change also yields a minor); a `fix:`-only → `0.0.1`; docs/chore-only mints nothing.
- While `release/X.Y.Z` is open, `development` builds the next minor (`X.(Y+1).0-alpha.N`). A release branch deleted without shipping no longer counts; its tags stay and a re-cut continues their counters.
- After `v0.1.0` stable exists, the next `feat:` on `development` → `v0.2.0-alpha.1` (a `fix:` → `v0.1.1-alpha.1`).

## Dependencies

**Conan** (portable, via `conanfile.py`): `nlohmann_json`, `spdlog`, `fmt`, `gtest` (test-only).

**System** (JetPack apt / pkg-config): GStreamer 1.0 (`gstreamer-1.0`, `-sdp`, `-app`, `-video`), OpenCV 4.

Conan packages are resolved automatically on `cmake --preset ...` via `cmake/conan_provider.cmake`. Never manually install Conan packages.

## Architecture

Hexagonal (ports & adapters), per-module. Each module lives under both `src/` subtrees:

```
src/
├── domain/<module>/     # Pure C++ — entities, value objects, invariants. No I/O, no heavy libs.
├── app/<module>/        # Use-case services, orchestration. Depends on domain + ports only.
├── adapters/<module>/   # GStreamer, filesystem, OpenCV. Implements ports.
└── <module>/ports/      # Abstract interfaces (pure virtual). Stable contracts between layers.
```

Dependency direction: `adapters → ports/app/domain`, `app → ports/domain`, `domain → nothing external`.

**Forbidden**: `domain/` importing from `adapters/`; ports exposing GStreamer/OpenCV types; utils that import heavy libs and get used by domain.

## Pipeline

The end-to-end intended flow:

```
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

Per-stage notes:

- **Capture (per camera)**: one GStreamer pipeline per IMX477. Pull-based `ICaptureFrame::Capture() → std::optional<Frame>`. The appsink is capped at 5 in-flight buffers — anything that pins a `GstBuffer` downstream eats into that cap.
- **Preprocess (per camera)**: raw NV12 `Frame` → `FrameBundle{ source_frame, ai_frame }`. Grayscale/Binary AI paths touch only the Y plane (no color conversion); RGB does NV12→RGB. `source_frame` is a value-copy of the raw — same `owner` shared_ptr, no pixel copy.
- **Materialize**: `sst::buffer::MaterializeFrame(bundle.source_frame)` deep-copies the source planes into an owned `vector<uint8_t>`. After this the GstBuffer is released. Called by the producer right before `buffer.Push`, so nothing past this point pins the GStreamer appsink.
- **Per-camera buffer**: `LatestOnlySlot<FrameBundle>` (drop older bundles on overwrite). Decouples capture cadence from AI cadence.
- **AI / tracking (per camera)**: consumes `ai_frame`; produces field / ball / (eventually) player detections. Unchosen bundles age out via buffer eviction — both frames and detections drop together.
- **Physics (shared)**: consumes detections from both cameras; estimates ball position / trajectory in world coordinates.
- **Decision (shared)**: takes physics output and picks **which camera** and **which `CropRect`** (zoom level + region in source-frame pixels) best frames the action. Hands the chosen `FrameBundle` + crop rect to postprocess.
- **Postprocess** (chosen frame only): NV12→BGR full-res → crop → resize to output resolution → format-convert. Expensive color conversion is paid here, not in preprocess. Pushes into the final buffer.
- **Final buffer**: small bounded queue between postprocess and the output stage.
- **Overlay (parallel)**: runs alongside the final buffer. Produces banner / scoreboard / event-info overlays from user/app state. Storage and streaming composite this on top of the final frame **if the user enabled it**.
- **Storage**: writes the (optionally overlaid) final frames to disk — local recording / archive.
- **Streaming**: sends the (optionally overlaid) final frames over the network — RTSP / HLS / etc.

The default `manual` pipeline uses both GStreamer camera chains, `ManualDecision` camera selection, OpenCV postprocessing, and clean recording plus optionally overlaid or side-by-side streaming. The selectable `hybrid_fuse` pipeline uses paired direct Argus capture → TensorRT `IDetector` → geometry/fusion/dedupe inside `DomainTracker` → `DomainDirector` pose → `CpuVirtualCameraRenderer` (selected camera's CPU NV12 crop) → the same recording and streaming sinks. Both expose `ILivePipeline` for health and thumbnails. Hybrid reports camera health as OK only after a rendered frame reaches both sinks; capture/render stalls report RECOVERING, terminal failures report DOWN even after the worker stops (rather than falling back to startup preflight health). Hybrid uses approximate rig geometry and has not been calibrated, GPU-optimized or HIL-validated; its detector engine must be provisioned explicitly. The dual-camera raw training proxy is disabled in hybrid mode because the direct-capture path does not feed it; clean recording and streaming still consume the rendered output. Persistent render rejection fails the session rather than leaving it healthy without output. There is no separate ball-trajectory physics stage or look-ahead delay ring.

## Module status

Built and working:

- [x] **Config** — JSON-loaded device/calibration/storage configs (`src/{domain,app,adapters}/config/`).
- [x] **Capture** — GStreamer adapter for dual IMX477 (`src/adapters/capture/frame/gstreamer/`).
- [x] **Buffer** — `LatestOnlySlot<T>`, `DropOldestRing<T>`, plus `MaterializeFrame` for releasing GstBuffer-backed frames at the buffer boundary (`src/domain/buffer/`).
- [x] **Network / control** — WiFi and Bluetooth BLE control modules.
- [x] **Processing** — `IPreprocessor` / `IPostprocessor` ports + OpenCV adapter (Grayscale / Binary / RGB AI modes; crop + resize + format-convert post). `FrameBundle`, `CropRect`, `ColorMode` (`src/{domain,app,adapters}/processing/`).
- [x] **Pipeline orchestration** — default `PipelineOrchestrator` runs both GStreamer cameras with manual choice, and selectable `VisionLivePipeline` runs paired direct capture through detector, tracker, director and pose-driven CPU render into the same record/stream sinks. The latter remains offline-verified only.
- [x] **Storage** — `RecordingService` (`src/app/storage/services/recording_service/`) + GStreamer continuous recorder write MP4s to disk; `DownloadServer` enumerates them and mints TTL download tokens.
- [x] **Streaming** — `StreamingService` (`src/app/streaming/services/streaming_service/`) fans out to an RTSP app-stream server + RTMP streamer (`src/adapters/streaming/`). RTSP `StartAppStream` is started by `WifiDirectHandler::HandleStart` when the WiFi-Direct group forms (the server listens; the x264 encode is instantiated lazily per connected viewer via `media-configure`, so idle costs no encode) and torn down by `SessionCleanup`.
- [x] **Overlay** — `OverlayHandler`, cairo renderer, GStreamer compositor, proto→domain mapper (`src/{domain,app,adapters}/overlay/`). The live pipeline composites available overlay frames on the streaming branch, not the clean recording branch.
- [x] **Decision / framing** — `ManualDecision` handles manual camera selection; `DomainDirector` produces `VirtualCameraPose` and `CpuVirtualCameraRenderer` selects/clamps a source crop in hybrid mode.
- [x] **AI / tracking foundation** — `IDetector` has TensorRT RF-DETR, replay and synthetic adapters; `DomainTracker` wraps the existing geometry, dedupe and tracking pipeline. Detector accuracy and engine provisioning still need polish.

Not started:

- [ ] **Physics** — ball trajectory estimation beyond the existing approximate panorama projection.
- [ ] **Microphone** — MAX4466 dual-mic integration.

> **No database module.** There is no SQLite/DB module in `src/` and no `db/` directory. Recording metadata is enumerated directly from the filesystem (`DownloadServer` over the MP4 files in `cfg.storage.video`). Earlier docs claimed a SQLite + `DbSeeder` module — that was never built.

> **No hardware H.264 encoder on the Orin Nano.** The Jetson Orin Nano has no NVENC; `nvv4l2h264enc` does not resolve on this silicon. Recording, RTSP preview, and RTMP must use software encode (`x264enc speed-preset=ultrafast tune=zerolatency`, reading system memory — no `nvvidconv`/NVMM hop). Element resolution happens at `gst_parse_launch` runtime, so a missing `x264enc` keeps the container build green and fails only on-device — `x264enc` lives in `gstreamer1.0-plugins-ugly` (add to the sysroot, not the already-installed *bad*). **Capacity ceiling:** software `x264enc` cannot sustain **1080p60** (~0.64× realtime on-device), and one CPU encoder is shared across record + preview + stream. So `kSupportedVideoModes` (`src/domain/common/models/video-quality.hpp` — `{1080p30, 720p60, 720p30}`) is the single source of truth for both `DeviceInfoResponse.supported_modes` and record/stream mode validation, the streaming default must be an advertised mode, and every software-encode path gets a `leaky=downstream` pre-encoder queue (drop frames, never a corrupt `moov`). Deep-dive: [docs/solutions/tooling-decisions/software-h264-encode-ceiling-no-nvenc-2026-07-01.md](docs/solutions/tooling-decisions/software-h264-encode-ceiling-no-nvenc-2026-07-01.md).

## Networking

NetworkManager owns the Ethernet address on `enP8p1s0` (`Wired connection 1`) so SSH/HIL remains reachable even if firmware stops. The firmware arbiter selects the LAN path at boot and on carrier edges: Ethernet wins when plugged in, WiFi STA takes over when Ethernet drops; on Ethernet return it tears STA down before committing Ethernet. This replaces the R21 no-surprise-migrate rule for carrier return. Operator `SelectLanPath` keeps its existing semantics. The firmware must not change NM/netplan ownership or flush an Ethernet address it did not install. NM can briefly address Ethernet before the carrier monitor tears STA down; the HIL acceptance bound is 5 seconds of overlap on 10.10.1.0/24.

## Persistence

No database. Config is JSON-loaded (`src/{domain,app,adapters}/config/`); recordings are MP4 files on disk under `cfg.storage.video`, enumerated directly by `DownloadServer`. There is no SQLite, no `db/` directory, and no `DbSeeder` — do not add one for the hardware demo (filesystem enumeration is the contract).

## Models

Every domain model (struct/class in `src/domain/<module>/models/`) must ship a `fmt::formatter` specialization so it can be logged via `spdlog`/`fmt`. Place formatters in `src/domain/<module>/models/formatter/<model>-fmt.hpp` and re-export them from a sibling `_fmt.hpp` aggregator (see [src/domain/config/models/formatter/](src/domain/config/models/formatter/) and [src/domain/processing/models/formatter/](src/domain/processing/models/formatter/) for the pattern). When you add or rename a model, add/update its formatter in the same change.

## Documented solutions

`docs/solutions/` — documented solutions to past problems (bugs, best practices, workflow/tooling decisions), organized by category with YAML frontmatter (`module`, `tags`, `problem_type`). Relevant when implementing or debugging in documented areas (e.g. proto-contract logic alignment, the cpp→main consolidation).

## Style

Google C++ Style Guide. C++20, `CMAKE_CXX_EXTENSIONS ON`. Headers and sources co-located (no separate `include/`). `SST_REPO_ROOT_DIR` macro available at compile time for resolving config paths in tests.

## No skeletons, no TODOs, no stubs

Ship final, working code. **No skeletons.** A class whose method body is `log("not implemented"); return kUnimplemented;` is a skeleton — do not write it, and if you find one, finish it or delete it. A controller whose route handler is "provisional, until the .proto arrives" is a skeleton — wire the real verb today.

The same rule applies to: `// TODO`, `// FIXME`, commented-out CMake blocks, "uncomment when ready" markers, adapter classes whose only contents are `// TODO: bluez wiring`, and ports with no concrete implementation behind them. If a piece of work has to be deferred, do not leave a placeholder in the tree — track it outside the codebase.

If a new feature needs a new system dep, install it in the sysroot via `compiler-image/sysroot/003_install_extra_pkgs.sh` (and bump `compiler-image/VERSION`), link it in `CMakeLists.txt` as `REQUIRED`, and use it. Do not add a header that includes the not-yet-installed library "to be filled in later."

## Adding system dependencies to the JetPack sysroot

The L4T r39.2 BSP sample rootfs does not include every `-dev` package — when a new system dep is needed (e.g. `sdbus-c++`, `gst-rtsp-server`), add the matching Ubuntu **noble** (24.04) `arm64` `.deb` URL to [compiler-image/sysroot/noble-deb-urls.txt](compiler-image/sysroot/noble-deb-urls.txt) (resolve the exact version + dep closure with `apt-get install --print-uris` against the assembled rootfs). `003_install_extra_pkgs.sh` extracts that list, and `compiler-image/Dockerfile` runs it *before* `002_fix_sysroot.sh`, so newly extracted libraries are picked up by the symlink-fix and `.so` linker-stub passes automatically. Then bump `compiler-image/VERSION` (`v<n>+1`) and the `FROM` tag in `.devcontainer/Dockerfile`; the push publishes the new image.

## CLI Flags

The `sst_cam_firmware` binary accepts the following command-line arguments:

| Flag | Description |
|------|-------------|
| `--version` | Print version information (e.g. `sst_cam_firmware v0.1.0-alpha.12 (git 7394384)`) and exit 0 |
| `-h`, `--help` | Print usage and exit 0 |
| *(no arguments)* | Start the firmware (normal systemd behavior) |
| Any unknown argument | Print usage to stderr and exit 2; **never starts the firmware** |

The version string is constructed at CMake configure time from:
- `SST_RELEASE_TAG` env var (set by release workflow), or `git describe --tags --always --dirty` as fallback, with `dev` when empty
- Short git SHA from `git rev-parse --short HEAD`

This allows `sst_cam_firmware --version` to run safely while the systemd service is active — it prints the version and exits immediately without touching BLE, cameras, or WiFi.

## Paseo playbooks

The repo-local playbooks live in `.paseo/plugins/playbooks/` (v2, 2026-12-16). `change` is a hidden implement/review loop; `feature`, `bugfix`, `chore` and `hotfix` run evidence → [plan | reproduce] → change → docs → record (OKF entry in `knowledge/`) → PR → GitHub CI → merge. GitHub CI is the only full suite: there is no local checks step, and agents run only the tests for what they changed. PRs into `development` merge automatically on green CI (squash). PRs into `main` (hotfix, release) wait at a gate until Raul approves them on GitHub (the ruleset needs 1 review), then merge and sync `main` into `development`. `hil` and `release` keep their hardware gates. Runs use isolated worktrees; defaults target `origin/development` (hotfixes target `origin/main`). Never bypass CI or the main ruleset (`--admin`). Validate changes with Paseo `validate_playbooks`, `shellcheck .paseo/plugins/playbooks/scripts/*.sh`, and the scripts' offline tests. Fresh isolated runs load playbooks from `origin/<base>`, so changes to these files take effect after the PR merges.

Playbook rules learned from runs:
- A red CI loops back to implement with the failed-job log saved under `/root/scratch/ci-logs/<run>/` on the box; a failure that also fails on the base branch is flagged and goes to Raul, not looped.
- The `hil` playbook ends with `record`: the result goes to `knowledge/` through a small `docs/` PR.
- HIL runs need Raul to prepare the scene first (lights on, people moving in both cameras for about 21 minutes). Launch `hil` only when he says the scene is ready.
- Updates to these AGENTS.md rules land as a `docs(agents):` PR opened and merged with `gh`, without the `chore` playbook (Raul, 2026-12-14): that playbook builds the whole firmware and takes too long for a rules-only change. A pre-push guard on rs-vm-37 blocks direct pushes to `development`.
- Tracker ideas already tried and rejected (see `docs/vision/tracker-evaluation.md` and `docs/vision/tracker-gap-bridging.md`): Mahalanobis 5σ gating, heading weight +0.2, hysteresis +0.05, size-aware cost, centre cost, tie-break 0.2, pre-birth lost recovery at 220 px, velocity damping exp(-s), proximity birth suppression. Don't retry them without new evidence.

## Scope guardrails

- CI/CD + docs changes here do **not** touch C++ / CMake / build-system code.
- Proto stays a git submodule; CI must keep `submodules: recursive` and the
  `sst_proto` codegen before tidy/build.
- No database, no NVENC, no skeletons/TODOs/stubs: see the sections above
  before adding any of these.

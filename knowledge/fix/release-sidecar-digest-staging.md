---
type: fix
title: Verify hybrid runtime modules from release-body digests
updated: 2026-12-17
tags: [installer, release, integrity, vision]
resource: [deploy/install.sh, deploy/install-test.sh, deploy/README.md]
---

# Verify hybrid runtime modules from release-body digests

A hybrid release carries `libsst_argus_hardware.so` and `libsst_tensorrt_detector.so` beside the firmware binary. The installer obtains each module's download URL from its release `.assets[]` entry, but reads its `sha256: <hex>  <filename>` line from the release's top-level `.body`. Reading a digest from each asset object incorrectly rejected valid releases as having no SHA-256. Staging verifies the actual downloaded bytes and aarch64 ELF type before the installer stops the running service.

A modern release with only one sidecar, an absent digest, or a mismatched digest is rejected before service stop. Historical binary-only releases remain installable; local `--binary` installs require both modules beside the binary. An install is a no-op only when the installed binary and each selected sidecar match the staged bytes; an unchanged binary with a changed sidecar still gets installed. This preserves existing release compatibility without weakening integrity checks for new sidecars.

The offline fixture in [install-test.sh](../../deploy/install-test.sh) uses release-shaped JSON with both sidecar assets and both digest lines in `.body`; it checks matching bytes, missing/mismatched digests, the binary-only case, and ordering before service stop. These tests exercise staging with local payloads and mocked download/ELF inspection, not a full Jetson installation. See [deployment behavior](../../deploy/README.md). This entry records playbook run `run_21161b` (the fix began as `141260c` in `run_350b06`); its PR link is pending the subsequent PR step.

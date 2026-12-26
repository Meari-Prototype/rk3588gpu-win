# Contributing Guide

[中文](CONTRIBUTING.md)

This guide describes the communication channels, merge policy, display safety rules, verification workflows, and documentation conventions for contributing to `rk3588gpu-win`.

## Development and Contributing Policy

- Internal mainline development may be ahead of the latest published release; the public repository is exported and updated on a release basis.
- Please open a [GitHub Issue](https://github.com/Meari-Prototype/rk3588gpu-win/issues) first for bugs, compatibility problems, or feature requests. For general usage questions and technical discussion, use [GitHub Discussions](https://github.com/Meari-Prototype/rk3588gpu-win/discussions).
- Do not open public issues for security vulnerabilities; report them privately by following [SECURITY.en.md](SECURITY.en.md).
- Pull requests may be rejected or closed rather than merged verbatim, with the maintainer instead integrating a version compatible with the internal mainline.
- For hardware devices the maintainer does not own (such as other RK3588 boards, specific monitors, or built-in panels), related pull requests will remain open and will only be considered for merging into mainline after the maintainer obtains the device and completes end-to-end verification.
- `Signed-off-by` (DCO) lines are not required in commit messages.

## Display Testing Safety Rules (P0)

> **Warning**: Before writing or modifying any test program or script that displays visible output on screen, read [docs/testing/display-safety.md](docs/testing/display-safety.md) (in Chinese). Flashing or strobing test visuals are strictly prohibited because they can trigger photosensitive epilepsy. This is a P0 safety rule with higher priority than hardware damage or credential leaks.

Key requirements:

- No more than 3 large-area (larger than 64 pixels per side) luminance or color transitions in any 1-second window.
- Never alternate saturated red with other colors.
- When frame-to-frame visual differentiation is needed, use only a small marker (at most 64 pixels per side) with smooth motion or low-contrast changes.
- Never scroll full-screen or large-area high-contrast stripes or checkerboards.
- Visible windows must appear dark from the very first frame and never flash a white default window background before presenting.
- Do not keep flashing patterns behind optional flags or environment variables.

## Verifying Changes

The repository includes four layers of driver-focused verification tools that contributors can run according to the scope of their changes.

### Host Unit Tests and Runner Scripts

Host tests run on a Windows x64 build host without loading the driver or connecting a development board. See [docs/testing/host/README.md](docs/testing/host/README.md) and [docs/install/package/build/README.md](docs/install/package/build/README.md) (in Chinese) for prerequisites and details.

- Full kernel-driver logic and display unit test suite:

  ```
  pwsh -NoProfile -File test\run.ps1
  ```

- Change-based test selection:

  ```
  pwsh -NoProfile -File test\run-changed.ps1
  ```

- Targeted test suites or single-file kernel compilation check:

  ```
  pwsh -NoProfile -File test\run-core.ps1
  pwsh -NoProfile -File test\run-disp.ps1
  pwsh -NoProfile -File test\run-kshim.ps1
  pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\<file>.c
  ```

- Shared ioctl / WDDM ABI layout check and kernel log format check:

  ```
  pwsh -NoProfile -File tools\check-abi.ps1
  python -I tools\fmtcheck.py driver\*.c
  ```

- Host x64 unit tests after modifying Mesa fork code (`rk3588gpu-mesa`):

  ```
  pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test
  ```

- Host CI entry point (runs compile checks, host unit tests, and related items for changed files):

  ```
  python -I tools\ci\host-ci.py
  ```

### Probes

Probe executables are built on the host and run on the board to exercise kernel interfaces and graphics, video, and compute APIs:

- **Kernel interface probes**: `kmtprobe` and `kmtsmoke`, built via `tools\build-kmtprobe.ps1` and `tools\build-kmtsmoke.ps1`. See [docs/testing/board/kmt-tools/README.md](docs/testing/board/kmt-tools/README.md) (in Chinese).
- **Graphics, video, and compute probes**: located under `mesa/tests/` (including `d3d11probe`, `d3d12probe`, `d3d9probe`, `vkmini`, `vkgfx`, `vkcompute`, `vkswap`, `glprobe`, `clprobe`, `vdecprobe`, `vencprobe`, and others), built per architecture with `mesa\tests\build-tests.ps1`. See [docs/testing/board/graphics-probes/README.md](docs/testing/board/graphics-probes/README.md) and [mesa/README.md](mesa/README.md) (in Chinese).

### Conformance Test Scripts

Build, execution, and baseline-comparison scripts for external conformance suites:

- **Vulkan / OpenGL / WebGL / WebGPU CTS and Driver Verifier**: see [docs/testing/conformance/README.md](docs/testing/conformance/README.md) (in Chinese).
- **OpenCL CTS** (`tools/cts/`): see [docs/compute/opencl-testing/cts/README.md](docs/compute/opencl-testing/cts/README.md) (in Chinese).
- **D3D12 external test suite (vkd3d-proton)** (`tools/vkd3d/`): see [docs/d3d12/testing/suites/README.md](docs/d3d12/testing/suites/README.md) (in Chinese).
- **Video conformance bitstreams** (`tools/vconf/`): see [docs/video/testing/conformance/README.md](docs/video/testing/conformance/README.md) (in Chinese).

### Board Runner and Hardware Regression

If you have a development board configured with OpenSSH and PowerShell 7, you can validate driver packages directly on hardware:

- **Module criteria runner** (`tools/ci/board-run.ps1`): connects to the board over SSH from the host and runs slices defined in each module's `board-checks.psd1`. Set the `RK3588GPU_BOARD_HOST` environment variable to your board's SSH hostname or alias, or pass `-BoardHost`; the scripts have no built-in hostname and stop with an error when neither is given:

  ```
  pwsh -NoProfile -File tools\ci\board-run.ps1 -List
  pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <doc-id>[:<slice>]
  ```

  See [docs/testing/board/README.md](docs/testing/board/README.md) (in Chinese) for prerequisites and interpreting summaries.
- **Full board regression script**: driver packages include `run-stage2-t4b.ps1` in the package root; see [docs/testing/board/regression/README.md](docs/testing/board/regression/README.md) (in Chinese).
- **Diagnostics and log collection**: run `tools\gpudiag.ps1` on the board to query driver state and counters, and `tools\fetch-logs.ps1` on the host to collect logs; see [docs/testing/helpers/diag-tools/README.md](docs/testing/helpers/diag-tools/README.md) (in Chinese).

## Documentation and Comment Conventions

- Module documentation under `docs/` is written in Chinese and records current status, design, interfaces, testing, and troubleshooting; see [docs/README.md](docs/README.md).
- Reader-facing documentation and code comments describe only current behavior, constraints, and rationale—do not include task IDs, issue numbers, internal tracking codes, dates, commit hashes, driver package versions, or development history (except date columns in module `testing.md` verification tables and `design.md` decision tables).
- Code and script comments explain intent, preconditions (such as IRQL and locking), and why a design choice was made rather than restating code line by line; runtime log and console strings remain in English.
- INF and `.rc` files stay ASCII with English comments.
- Save documentation as UTF-8 without BOM; keep `.sh` scripts with LF line endings.
- When changing module behavior, interfaces, registry switches, or test criteria, update the corresponding module documentation under `docs/`.

## Licensing and Third-Party Code

- Original code and documentation in this project are released under the MIT License; see [LICENSE](LICENSE).
- Include an `SPDX-License-Identifier` header in newly added source files.
- If you incorporate or reference third-party code, lookup tables, or headers, preserve original copyright and license notices, verify license compatibility, and update [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md), its English version [THIRD-PARTY-NOTICES.en.md](THIRD-PARTY-NOTICES.en.md), and `LICENSES/`.
- `Signed-off-by` is not required.

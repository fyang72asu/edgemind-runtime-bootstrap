# EdgeMind Runtime — Day 1 Bootstrap Report

Date: 2026-12-31
Scope: Day 1 repository and product baseline acceptance.

## Acceptance checklist

| Criterion | Status | Evidence |
|---|---|---|
| PRD, ADR and architecture documents have no conflicts | Pass with note | Reviewed `docs/PRD.md`, `docs/ARCHITECTURE.md`, `docs/PLATFORM_SUPPORT.md`, `docs/API_CONTRACTS.md`, `docs/ROADMAP_7_DAYS.md`, ADRs 0001–0005. Layering, engine-neutral boundary, local-first provider policy, HarmonyOS NAPI approach, and macOS architecture policy agree. |
| macOS arm64 and x86_64 included in platform matrix | Pass | `README.md`, `docs/PRD.md`, `docs/PLATFORM_SUPPORT.md`, `docs/ADR/0005-macos-dual-architecture.md`. |
| CI configures three build targets | Pass (workflow now tracked; execution unverified) | `.github/workflows/core-ci.yml` defines `macOS arm64`, `macOS Intel x86_64`, `Linux x86_64` with runner architecture verification and is tracked in Git. Workflow execution and runner labels remain unverified remotely. |
| CMake builds and passes basic tests | Pass on x86_64 host; arm64 compile-only | `./scripts/build-host.sh` configured, built and ran 1/1 `runtime_contract_test` successfully on macOS x86_64 (AppleClang 17.0.0, CMake 3.20.3). `MACOS_ARCH=arm64` compiled and linked an arm64 Mach-O binary, but tests could not execute on the Intel host (`BAD_COMMAND`, unknown system error -86). |
| `BOOTSTRAP_REPORT.md` lists verified and unverified items | Pass | This document. |

## Verified

- Repository is initialized, on `main`, with a GitHub remote; initial commits pushed.
- `core/` contains no llama.cpp headers and no platform-SDK dependencies (only C++17 standard library).
- Build, unit tests, and docs artifacts contain no model weights, secrets, or signing files.
- macOS x86_64: CMake configure, Release build, and `ctest` (1/1 passed) verified locally.
- macOS arm64: cross-compile and link verified locally; binary is arm64 Mach-O.
- `docs/PLATFORM_SUPPORT.md` and ADR-0005 consistently state arm64 and x86_64 are separate first-class targets; universal2 deferred.
- `docs/DEPENDENCY_INVENTORY.md` template exists; no inference engine source added.

## Not verified

- macOS arm64 native test execution (requires Apple Silicon host or CI runner).
- Linux x86_64 build and tests (CI-only; no local Linux host).
- GitHub Actions workflow execution, including validity of runner labels `macos-26` and `macos-26-intel`.
- HarmonyOS NEXT NAPI and Android JNI host targets (out of Day 1 scope).
- Real model inference (not part of bootstrap; llama.cpp not integrated).

## Unresolved items and risks

1. **Runner label validation**: confirm `macos-26` and `macos-26-intel` are valid GitHub-hosted runner labels before relying on CI.
2. **No llama.cpp dependency yet**: expected for Day 1; license/version pin remains open for Day 5.

Resolved since first report: `.github/workflows/core-ci.yml` is tracked again; `notes/` is removed from Git tracking and ignored.

## Suggested commit message

`Add Day 1 bootstrap acceptance report`

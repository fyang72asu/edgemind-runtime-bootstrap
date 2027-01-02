# Day 2 — Runtime Validation & Mock Engine Hardening Report

Date: 2026-12-31
Branch: `feature/runtime-lifecycle-hardening`
Base Day 1 commit: `c59065f`
Working tree: uncommitted changes for independent review (no commit/push performed)

## 1. Summary of changes
- Replaced Release-disabled `assert` checks with an active `CHECK` helper shared by both unit tests.
- Removed the unsupported concurrent-destruction test; replaced it with a standards-compliant shutdown-waits-for-generation test and added concurrent-shutdown and shutdown-vs-load/unload race tests.
- Defined and documented transactional engine load/unload failure contracts (ADR-0007, `engine.h`, `API_CONTRACTS.md`, ADR-0006, `ARCHITECTURE.md`).
- Changed Runtime unload-failure handling to retain loaded-model tracking, stay in `Error`, allow retry from `Error`, and make at most one final unload attempt during shutdown.
- Expanded Mock Engine to simulate returned failures, exceptions, blocking operations, partial initialization cleanup, cancellation, and event ordering.
- Added Linux ASan+UBSan and TSan CI jobs alongside existing three-architecture build/test jobs; added CTest timeouts.
- Added evidence package under `notes/day2-regression/`.

## 2. Findings addressed (F-01 through F-08)

| Finding | Status | Evidence |
|---|---|---|
| F-01 Release assertions | FIXED | `tests/unit/test_check.h` active `CHECK`; both test files use it; Release build tested and a scratch NDEBUG negative check exits non-zero (see `day2.test-release.log`). |
| F-02 Invalid concurrent-destruction test | FIXED | Removed concurrent-destruction test; added `test_shutdown_waits_for_generation_completion` verifying cancel, wait, unload-after-return, `Stopped`, then destruction after all calls joined. |
| F-03 Failed model-load cleanup contract | FIXED | Transactional load failure contract documented in `engine.h`, ADR-0007, API_CONTRACTS; Runtime explicitly clears tracking on failure; tests cover returned failure, exception, partial-resource cleanup, retry, and shutdown-no-unload. |
| F-04 Failed model-unload resource tracking | FIXED | Runtime retains tracking and `Error` on failure/exception; retry allowed from `Error`; shutdown performs at most one final attempt then `Stopped`; tests cover failure, exception, retry, shutdown, repeated shutdown. |
| F-05 Concurrent shutdown | FIXED | `test_concurrent_shutdown`: two shutdown threads, cancel, unload at most once, both return, `Stopped`. |
| F-06 Shutdown racing lifecycle ops | FIXED | `test_shutdown_while_load_blocked`, `test_shutdown_while_unload_blocked` verify no concurrent unload, single teardown, `Stopped`. |
| F-07 Engine exceptions | FIXED | Tests for exceptions from load, unload, generate; null engine behavior; Runtime catches exceptions and maps to `Internal`; state/tracking checks. |
| F-08 Sanitizer validation | PARTIAL (local FIXED, CI unverified) | Local ASan+UBSan and TSan builds/tests passed on macOS x86_64; CI workflow adds Linux ASan+UBSan and TSan jobs; new CI jobs are not yet executed because changes are uncommitted/unpushed. |

## 3. Exact files changed
Modified:
- `core/include/edgemind/engine.h` (contract comments only; no signature change)
- `core/src/runtime.cpp` (load failure explicit tracking clear; unload failure retains tracking and permits retry from `Error`)
- `tests/unit/runtime_contract_test.cpp` (active `CHECK` helper, function wrapper, non-zero exit on failure)
- `tests/unit/runtime_lifecycle_test.cpp` (rewritten Mock Engine + expanded deterministic tests)
- `CMakeLists.txt` (CTest `TIMEOUT 60` for tests)
- `.github/workflows/core-ci.yml` (added `asan-ubsan` and `tsan` jobs; existing jobs preserved)
- `docs/ADR/0006-runtime-concurrency-and-lifecycle.md`
- `docs/API_CONTRACTS.md`
- `docs/ARCHITECTURE.md`

Added:
- `docs/ADR/0007-engine-resource-ownership-and-failure-contracts.md`
- `tests/unit/test_check.h`
- `reports/day2-runtime-validation.md`
- `notes/day2-regression/` evidence package (ignored by Git)

## 4. Engine load/unload failure contract (ADR-0007)
- `load_model`: transactional failure — on non-OK result or exception, partially acquired model resources must be released and the engine must be unloaded (`is_loaded() == false`); retry safe.
- `unload_model`: on non-OK result or exception, the loaded model must remain intact and tracked as loaded; retry safe.
- Engine destructor must release remaining resources (including after failed load/unload).
- Cross-thread `cancel()` during `generate()` and no callbacks after `generate()` returns remain required.

## 5. Runtime state-transition changes
- `unload_model` is now allowed from `ModelLoaded` and from `Error` when `engine_model_loaded_` is true (retry after failure).
- Unload failure/exception retains `engine_model_loaded_` and `loaded_model_id_`, enters `Error` (exceptions map to `Internal`); `generate` returns `NotFound`, duplicate load returns `Busy`.
- Successful unload retry clears tracking and enters `Ready`.
- `shutdown` after failed unload: makes at most one final unload attempt, clears tracking regardless of result, enters `Stopped`; repeated shutdown does not retry unload.
- Load failure/exception explicitly clears tracking (`engine_model_loaded_ = false`, empty ID), state `Error`, shutdown does not call unload.
- No other state transitions changed.

## 6. Test cases added / updated
Contract test (now active in Debug and Release): original lifecycle contract checks under `CHECK`.

Lifecycle tests:
- `test_generate_before_load`, `test_wrong_model_id`, `test_load_unload_and_duplicate_load`
- `test_concurrent_generate_busy`, `test_unload_during_generation_busy`
- `test_shutdown_during_generation`, `test_shutdown_waits_for_generation_completion` (replaces destruction test; event ordering cancel → generate_returned → unload → shutdown_returned)
- `test_concurrent_shutdown`
- `test_repeated_shutdown`, `test_cancel_during_generation`
- `test_generation_failure_and_recovery`
- `test_load_failure_partial_cleanup_and_recovery`
- `test_load_exception_cleanup_and_retry`
- `test_shutdown_after_failed_load_does_not_unload`
- `test_unload_failure_retains_tracking_and_retry`
- `test_unload_exception_and_shutdown_teardown`
- `test_shutdown_after_failed_unload_single_retry`
- `test_generate_exception_recovery`
- `test_null_engine_behavior`
- `test_shutdown_while_load_blocked`
- `test_shutdown_while_unload_blocked`
- `test_callback_reentrancy_and_lifetime`

All synchronization uses mutex/condition variables/event recording with bounded waits; no `sleep_for`.

## 7. Actual commands executed and results

### Debug
- `cmake -S . -B <tmp>/debug -DCMAKE_BUILD_TYPE=Debug -DEDGEMIND_BUILD_TESTS=ON`
- `cmake --build <tmp>/debug --parallel` → success
- `ctest --test-dir <tmp>/debug --output-on-failure` → 2/2 passed, exit 0

### Release
- `cmake -S . -B <tmp>/release -DCMAKE_BUILD_TYPE=Release -DEDGEMIND_BUILD_TESTS=ON`
- `cmake --build <tmp>/release --parallel` → success
- `ctest --test-dir <tmp>/release --output-on-failure` → 2/2 passed, exit 0
- Release CHECK activity proof: scratch copy of contract test with a forced false `CHECK`, compiled with `-DNDEBUG`, exited non-zero (recorded in `notes/day2-regression/day2.test-release.log`).

### Repeated lifecycle tests
- 50 iterations each of Debug and Release `runtime_lifecycle_test` executables → all passed.

### Sanitizers (local macOS x86_64, AppleClang 17.0.0)
- ASan+UBSan: `-fsanitize=address,undefined -fno-omit-frame-pointer -g` + linker flags, Debug; `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 ctest ...` → 2/2 passed. Limitation: `detect_leaks=1` is unsupported on this macOS ASan platform (aborts at startup); leak detection not available locally.
- TSan: `-fsanitize=thread -fno-omit-frame-pointer -g` + linker flags, Debug; `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1 ctest ...` → 2/2 passed, no race/deadlock diagnostics.

### Diff/status
- `git diff --check` → clean (exit 0).

## 8. Known remaining risks
- Unload retry/shutdown cleanup correctness depends on engines honoring ADR-0007; not verified against a real engine.
- Shutdown makes only one final unload attempt even if it fails; remaining resources rely on engine destructor per ADR-0007.
- Concurrent calls with Runtime destruction remain unsupported (documented; no test claims otherwise).
- Sanitizer CI jobs on Linux are configured but unverified on GitHub until pushed.
- Tests still use mock engines; no stress/soak or fuzz testing.
- Local host is macOS x86_64; arm64/Linux native runs rely on existing CI evidence.

## 9. Public API / ABI impact
- No public method signature or enum changes.
- `engine.h` adds documentation comments only.
- `runtime.h` unchanged in Day 2 (same private layout as Day 1).
- Behavior change (documented): unload failure retains tracking, `Error` allows unload retry, shutdown has single final unload attempt.

## 10. CI status
- Workflow `.github/workflows/core-ci.yml` now contains: existing matrix (`macOS arm64` on `macos-26`, `macOS Intel x86_64` on `macos-26-intel`, `Linux x86_64` on `ubuntu-latest`) plus `ASan+UBSan Linux x86_64` and `TSan Linux x86_64` jobs on `ubuntu-latest`.
- Last observed GitHub run for Day 1 commit `c59065f`: run `52939694981` (PR #1) completed success for all three original jobs (see `notes/day1-regression/day1.ci-status.md`).
- New sanitizer jobs and Day 2 changes are not pushed, so no CI run exists for them yet.

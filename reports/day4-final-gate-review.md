# Day 4 Final Independent Gate Review

Date: 2026-01-01
Reviewer role: independent senior C++ systems engineer / code reviewer
Repository: `edgemind-runtime-bootstrap`
Branch: `feature/runtime-lifecycle-hardening`
Review target: Day 4 macOS local-first inference runtime integration (uncommitted changes on top of `98acada`)
Review mode: read-only review; no production/test/CMake/README/Git-history changes made except creating this report

## A. Executive Decision

**NEEDS_FIXES**

The Day 4 functional workflow, cancellation/callback behavior, and lifecycle handling are implemented correctly and passed fresh local macOS x86_64 Debug/Release real-GGUF tests. Reviewer additionally executed Adapter ASan-only (5/5 passed) and the example under ASan-only (passed).

However, one confirmed build-configuration defect was found:

- **F-D4-01 (High)**: `CMakeLists.txt` links the new example target `edgemind_macos_local_runtime` to `Threads::Threads`, but `find_package(Threads REQUIRED)` is only executed inside `if(EDGEMIND_BUILD_TESTS)`. Configuring the supported adapter build with tests disabled (`-DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF`) now fails during CMake generation with `Target "edgemind_macos_local_runtime" links to target "Threads::Threads" but the target was not found`. This configuration worked at `98acada` and is a Day 4 regression.

Because a demonstrable build regression exists in the Day 4 changes, the gate is NEEDS_FIXES rather than PASS/PASS_WITH_WARNINGS. The fix must be made separately; it was not modified during this review.

## B. Git Integrity Review

### Observed commands
```bash
git status --short
git branch --show-current
git log --oneline --decorate -10
git show --stat 98acada
git show --format=fuller --no-patch 98acada
git diff HEAD --stat
git diff --cached --stat
```

### Findings
- Branch: `feature/runtime-lifecycle-hardening` (expected).
- HEAD: `98acada Integrate llama.cpp adapter and harden engine lifecycle`; parent `c59065f`.
- `98acada` contains exactly the Day 2 + Day 3 scope (25 files): Core/Runtime/ADR/docs/CI/CMake/README/THIRD_PARTY_NOTICES, `engines/llama_cpp/` adapter + private test hooks, Day 2/Day 3 unit/integration tests, and `reports/day2-runtime-validation.md`, `reports/day3-adapter-design.md`, `reports/day3-final-gate-review.md`, `reports/day3-implementation-report.md`, `reports/day3-risks-and-limitations.md`. No Day 4 example/test/report paths appear in `98acada`.
- Day 4 changes are uncommitted:
  - Modified tracked: `CMakeLists.txt`, `README.md`
  - Untracked: `examples/`, `tests/integration/day4_macos_local_runtime_integration_test.cpp`, `reports/day4-design.md`, `reports/day4-implementation-report.md`, `reports/day4-risks-and-limitations.md`
  - Staged changes: none (`git diff --cached` empty).
- No unexpected deletions/overwrites observed; Day 2 and Day 3 reports/evidence are preserved; no Day 4 file was accidentally included in `98acada`.
- Commit authorization note: Although the earlier Day 3 review template said not to commit and the Day 4 template repeated no-commit language, the human operator explicitly clarified/authorized **"先提交 Day2+Day3，再实施 Day4 且不提交"**. `98acada` matches that authorization; Day 4 remains uncommitted. No push/merge was performed.

## C. Architecture Review

Observed source:
- `examples/macos_local_runtime/main.cpp`
- `tests/integration/day4_macos_local_runtime_integration_test.cpp`
- `CMakeLists.txt`, `README.md`
- Core `Runtime` and `LlamaCppEngine` implementation (unchanged from `98acada`)

Assessment:
- The example constructs `LlamaCppEngine`, transfers ownership into `Runtime` via `std::unique_ptr<IInferenceEngine>`, and drives the primary workflow exclusively through the public `Runtime` API: `state`, `load_model`, `generate`, `cancel`, `unload_model`, `shutdown`.
- A raw `LlamaCppEngine*` is retained only to query `is_loaded()` as a resource-release check; it does not bypass Runtime for inference/lifecycle operations. This satisfies the "do not bypass Runtime" intent.
- The example is a genuine executable CLI workflow: real GGUF load, streaming write/flush of token deltas to stdout, cross-thread cancellation, sequential requests, unload/reload, shutdown, repeated shutdown, and clear failure exits. It is not merely a unit-test wrapper.
- Model path configuration is portable/explicit: `--model <path>` or `EDGEMIND_TEST_MODEL_PATH`; missing path exits 2 with clear message; missing file returns `InvalidArgument`; invalid GGUF returns `ModelLoadFailed`. No hardcoded user path, no download behavior, no model committed.
- Public API changes: none. No llama.cpp types exposed through public headers.

## D. Cancellation and Callback Review

### Observed synchronization
- Canceller runs in a separate `std::thread` in both example (`main.cpp:113-143`) and integration test (`day4...test.cpp:85-115`).
- Coordination uses `std::mutex` + `std::condition_variable` with bounded `wait_for(10s)`; no arbitrary `sleep_for` in test logic.
- Callback signals `first_token_seen`/`cancel_token_seen`, notifies canceller, then waits for `cancel_done`/`cancel_issued`; canceller releases the sync mutex before calling `runtime.cancel(...)`, then re-locks to set done and notifies.
- Deadlock assessment: callback runs on generating thread with no engine/Runtime mutex held; canceller calls Runtime::cancel which takes Runtime mutex briefly and engine cancel_mutex only; callback's wait releases sync mutex. No lock-order inversion between app sync mutex, Runtime mutex, operation_mutex, and cancel_mutex. Callback blocking cannot deadlock the cancellation path.
- Callback exception test (`day4...test.cpp:78-83`) throws from callback; adapter catches it and returns `ErrorCode::Internal`; Runtime stays `ModelLoaded`, engine remains loaded; subsequent cancellation/generation succeeds.
- Unique request IDs are used (`day4-req-1`, `day4-req-callback-throw`, `day4-req-cancel`, `day4-req-2`, `day4-req-3`; post-shutdown id).
- No callback after generate return / shutdown: source inspection of unchanged `LlamaCppEngine` confirms callbacks execute synchronously inside `generate` with no worker threads. The Day 4 test/example assertions (`first_returned`/chunk-count checks) are structurally weak because they are non-atomic synchronous flags checked only on the same thread; they do not independently prove absence of a hypothetical background callback (F-D4-05 low). Existing Core `test_callback_reentrancy_and_lifetime` and adapter source inspection cover the contract.
- Observed real run cancellation evidence: `cancelled status=7` / `day4 runtime cancel status=7 tokens_before_cancel=[,]`; post-cancel generation succeeds and Runtime returns to `ModelLoaded`.

## E. Runtime Lifecycle Review

Verified by fresh execution and source review:
- Initial `Created`; load success -> `ModelLoaded`; engine `is_loaded=true`.
- Missing model path -> `Runtime::load_model` returns `InvalidArgument`, Runtime `Error`, no tracking, `unload_model` `NotFound`; retry valid model succeeds.
- Invalid GGUF -> `ModelLoadFailed`, Runtime `Error`, engine unloaded, `unload_model` `NotFound`; retry valid model succeeds.
- Callback exception -> `Internal`, Runtime returns `ModelLoaded`, model remains loaded.
- Cancel during generation -> `Cancelled`, Runtime `ModelLoaded`, subsequent generation succeeds.
- Unload -> `Ready`, engine `is_loaded=false`, repeated unload `NotFound`.
- Reload -> `ModelLoaded`, engine `is_loaded=true`; generate after reload succeeds.
- Shutdown -> `Stopped`, engine `is_loaded=false`; repeated shutdown stays `Stopped`; generate after shutdown returns `Busy`.
- Example failure paths observed fresh: missing path exit 2; invalid GGUF exit 1 with `load_model failed: code=5`; nonexistent file exit 1 with code 1 (from earlier implementation evidence; source validation path unchanged).

Evidence limits:
- Resource cleanup verification is behavioral/flag-based (`is_loaded()` false, reload/unload/destroy and ASan-only execution), not direct heap-leak accounting. LSan is unavailable on local macOS (`detect_leaks=0`). Reviewer ASan-only run passed 5/5 plus example; this increases confidence but is not a leak-detector proof (risk L-D4-01 / F-D4-04).
- Unload-failure retention/retry and failed-unload shutdown are not injectable through the real llama adapter (llama free APIs are void); those paths are covered by preserved Core `runtime_lifecycle_test` mock-engine tests, not by Day 4 real-adapter integration. This is consistent with ADR-0007/0008 but should not be described as real-adapter unload-failure proof.

## F. CMake and Build Review

Verified:
- Core-only build (`EDGEMIND_WITH_LLAMA_CPP=OFF`, tests ON) configures/builds/tests unchanged: 2/2 passed.
- Example target is inside `if(EDGEMIND_WITH_LLAMA_CPP)`, so Core-only does not depend on llama.cpp.
- Example links production `edgemind_llama_cpp`; Day 4 integration test links production `edgemind_llama_cpp`; unit test remains linked to `edgemind_llama_cpp_testable`. Production/test-hook isolation from Day 3 is preserved.
- No duplicate target definitions; existing Day 3 targets preserved.
- No hardcoded user/model paths in CMake or source; model path is env/arg configured.
- Example builds and runs in Debug, Release, and ASan-only configurations when tests are ON.

Defect:
- `EDGEMIND_BUILD_TESTS=OFF` + `EDGEMIND_WITH_LLAMA_CPP=ON` configuration fails at `CMakeLists.txt:83` because `add_executable(edgemind_macos_local_runtime ...)` links `Threads::Threads` at line 85, while `find_package(Threads REQUIRED)` exists only inside `if(EDGEMIND_BUILD_TESTS)` at lines 26-28. Evidence: reviewer configure command printed:
  `CMake Error at CMakeLists.txt:83 (add_executable): Target "edgemind_macos_local_runtime" links to target "Threads::Threads" but the target was not found.`
- Recommended separate fix: ensure `find_package(Threads REQUIRED)` runs before the example target whenever adapter/example is enabled (e.g., top-level or inside adapter block), or otherwise provide the thread dependency correctly. Do not weaken existing build isolation.

## G. Findings

| ID | Severity | File and function | Description | Evidence | Impact | Recommended action |
|---|---|---|---|---|---|---|
| F-D4-01 | High | `CMakeLists.txt:83-85` (`edgemind_macos_local_runtime` target) vs `CMakeLists.txt:26-28` | New example target uses `Threads::Threads`, but `find_package(Threads REQUIRED)` only runs when `EDGEMIND_BUILD_TESTS` is ON | Fresh configure with `-DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF` fails with target `Threads::Threads` not found | A supported production adapter build (tests disabled) cannot configure; regression from `98acada` | Separate fix to make Threads discovery unconditional when adapter/example builds; verify tests-OFF configure/build/example run |
| F-D4-02 | Medium | CI/platform (`core-ci.yml`, working tree) | GitHub Actions, Linux, ARM64 validation not executed; Day 4 changes uncommitted | Local host macOS x86_64; no CI run for `98acada` or Day 4 diff | Cross-platform and CI gates unverified | After fixes/approval, commit/push feature branch and run CI incl. Linux adapter and macOS arm64 |
| F-D4-03 | Medium | Adapter sanitizer suites | Day 4 ASan+UBSan and TSan full-adapter runs were NOT RUN by implementer; historical failures are upstream llama.cpp `ggml-cpu/ops.cpp` findings. Reviewer did run ASan-only (5/5 + example PASS). | No Day 4 ASan+UBSan/TSan execution; historical reports M1; reviewer ASan-only execution output | Full-adapter sanitizer coverage remains unverified; do not mark ASan+UBSan/TSan passed | Keep upstream findings separate; isolate sanitizer instrumentation to EdgeMind targets (e.g., target-scoped flags over unsanitized pinned llama lib) or track upstream, then run |
| F-D4-04 | Low | `tests/integration/day4_macos_local_runtime_integration_test.cpp:147-154` / `examples/.../main.cpp:197-209` | Resource cleanup checks are observable `is_loaded()`/state flags plus reload/destroy; no LSan proof on macOS | `detect_leaks=0`; reviewer ASan-only pass; source RAII/destructor review | Leaks could still exist in paths not exercised; local leak detection unavailable | Run Linux CI ASan with `detect_leaks=1`; keep behavioral/ASan-only evidence accurately scoped |
| F-D4-05 | Low | Example/test late-callback assertions (`main.cpp:89-104`, `day4...test.cpp:63-72`) | `late_callback`/`first_returned` flags are non-atomic synchronous checks; they do not independently prove absence of a hypothetical background-thread callback or post-shutdown callback | Source inspection; adapter is synchronous with no worker threads; Core callback lifetime test exists | Test assertion alone is weak for cross-thread callback-after-return bugs | Optional future test strengthening with atomic/event/thread join; no production behavior change required for current synchronous contract |

## H. Test Matrix

| Target / configuration | Local or CI | Result | Evidence | Missing validation |
|---|---|---|---|---|
| Git integrity checks (`status`, branch, log, `show 98acada`, diff/cached) | Local | PASS | Commands listed in section B | No push/CI check |
| Core-only OFF Release build+ctest | Local | PASS (2/2) | Reviewer fresh configure/build/ctest | CI/Linux/ARM64 |
| Core Debug ctest | Local | PASS (2/2) | Reviewer fresh ctest | CI/Linux/ARM64 |
| Core Release ctest | Local | PASS (2/2) | Reviewer fresh ctest | CI/Linux/ARM64 |
| Adapter ON tests ON Debug + real GGUF ctest | Local | PASS (5/5) | Reviewer fresh ctest | CI/Linux/ARM64 |
| Adapter ON tests ON Release + real GGUF ctest | Local | PASS (5/5) | Reviewer fresh ctest | CI/Linux/ARM64 |
| Adapter ON tests OFF configure | Local | FAIL | CMake error: `Threads::Threads` target not found at `CMakeLists.txt:83` | Must fix F-D4-01 and re-verify build/example |
| Adapter ASan-only Debug + real GGUF ctest | Local | PASS (5/5) | Reviewer fresh run; `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` | LSan/CI |
| Example ASan-only + real GGUF | Local | PASS | Reviewer fresh run; all steps passed | LSan/CI |
| Example Debug + real GGUF | Local | PASS | Reviewer fresh run; all steps passed | CI/Linux/ARM64 |
| Example Release + real GGUF | Local | PASS | Reviewer fresh run; all steps passed | CI/Linux/ARM64 |
| Example missing model path | Local | PASS (exit 2, clear message) | Reviewer fresh run | None beyond platform portability |
| Example invalid GGUF | Local | PASS (exit 1, `ModelLoadFailed` code 5) | Reviewer fresh run | None |
| Day 4 Adapter ASan+UBSan | - | NOT RUN | Implementation report and review records; historical third-party findings | Must run or document isolated EdgeMind-only strategy |
| Day 4 Adapter TSan | - | NOT RUN | Implementation report and review records; historical third-party findings | Same |
| GitHub Actions / Linux / ARM64 | CI | NOT RUN | No CI evidence for `98acada` or Day 4 diff | Commit/push and run CI |
| LeakSanitizer `detect_leaks=1` | - | NOT AVAILABLE | Local macOS ASan limitation | Linux CI leak-enabled run |

## I. Risk Register

Existing Day 4 risks in `reports/day4-risks-and-limitations.md` are preserved and remain valid:

- M-D4-01 CI/Linux/ARM64 validation unavailable -> still open (F-D4-02).
- M-D4-02 Adapter sanitizer suites not rerun for Day 4 -> ASan+UBSan/TSan still NOT RUN; reviewer ASan-only pass slightly improves partial coverage.
- M-D4-03 Process-global llama backend lifecycle / stderr logging -> accepted limitation, unchanged.
- L-D4-01 LeakSanitizer unavailable locally -> still open (F-D4-04).
- L-D4-02 Unique request ID requirement -> still applicable; Day 4 uses unique IDs.
- L-D4-03 CPU-only / 2048-token cap / no chat template -> accepted limitation unchanged.
- L-D4-04 Test model licensing/provenance -> model external, not committed; unchanged.
- L-D4-05 Day 4 changes uncommitted -> still true; no Day 4 commit/push.
- L-D4-06 Cancellation depends on observable first token with bounded wait -> still valid low risk.

New review risk added by F-D4-01: adapter builds with tests disabled were broken by Day 4 example target; must be fixed before merging Day 4.

## J. Day 5 Readiness

**NO-GO**

Conditions to change readiness:
1. Apply a separate fix for F-D4-01 (Threads discovery for adapter/example builds), then verify `cmake -S . -B <dir> -DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF ...` configures/builds and the example runs; re-verify tests-ON Debug/Release.
2. Human review/approval, then commit/push Day 4 changes on the feature branch and run GitHub Actions (including Linux adapter + macOS arm64).
3. Keep adapter ASan+UBSan/TSan status accurately documented as NOT RUN until executed with an isolated/approved strategy; do not claim CI/sanitizer/platform success without evidence.

Stop here and wait for human approval before any fix, commit, or Day 5 work.

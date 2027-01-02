# Day 3 Final Independent Gate Review

Date: 2026-01-01
Reviewer role: independent senior C++ systems engineer / code reviewer
Repository: `edgemind-runtime-bootstrap`
Branch: `feature/runtime-lifecycle-hardening`
Working tree: uncommitted Day 2 + Day 3 changes (base HEAD `c59065f`)
Review scope: Day 3 llama.cpp Engine Adapter implementation and Gate Fix (B-01 cancel race, B-02 transactional load)

## A. Executive Decision

**PASS_WITH_WARNINGS**

B-01 and B-02 are genuinely fixed in the current working tree. Source inspection confirms the synchronization and ownership changes, and fresh local macOS x86_64 executions of all required Debug/Release/sanitizer gates passed:

- Core Debug: 2/2 passed
- Core Release: 2/2 passed
- Core ASan+UBSan: 2/2 passed (`detect_leaks=0`)
- Core TSan: 2/2 passed
- Adapter Debug with real GGUF: 4/4 passed
- Adapter Release with real GGUF: 4/4 passed
- Adapter ASan-only with real GGUF: 4/4 passed

No Critical or High defect was found in EdgeMind-owned code. This is not a clean PASS because:

- Adapter ASan+UBSan and TSan full-integration runs were not rerun for the Gate Fix; historical third-party llama.cpp/ggml sanitizer findings remain unresolved/unverified.
- GitHub Actions, Linux, and ARM64 validation have not been executed; the working tree is uncommitted/unpushed.
- LeakSanitizer is unavailable on the local macOS host (`detect_leaks=0`).

## B. Blocker Review

### B-01: Late cancellation race

**Status: FIXED**

#### Source code evidence
- `engines/llama_cpp/src/llama_cpp_engine.cpp:567-577` (`cancel`): request ID comparison and `cancel_requested.store(true)` happen inside the same `cancel_mutex` critical section.
- `engines/llama_cpp/src/llama_cpp_engine.cpp:422-434` (`generate` startup): `request_id` is copied before engine state mutation; `active_request_id.swap(...)` and `cancel_requested.store(false)` happen inside the same `cancel_mutex` critical section.
- `engines/llama_cpp/src/llama_cpp_engine.cpp:435-449` (`GenerationReset`): destructor takes `operation_mutex` then `cancel_mutex`, clears `active_request_id`, and resets `generating`.
- `engines/llama_cpp/src/llama_cpp_engine.cpp:369-390` (`unload_model`): `cancel_requested` reset and `active_request_id.clear()` happen in one `cancel_mutex` critical section.
- `engines/llama_cpp/src/llama_cpp_engine.cpp:130-133` (`abort_callback`): reads the atomic cancellation flag lock-free; no request state is accessed.
- Lock order is consistent across `load_model` (`242-367`), `generate` (`396-565`), `GenerationReset`, and `unload_model`: `operation_mutex -> cancel_mutex`. `cancel()` acquires only `cancel_mutex`. No inverse lock order exists, so no deadlock cycle is introduced.

#### Request A / Request B sequence analysis
Request A finishes -> `GenerationReset` clears `active_request_id` under `operation_mutex -> cancel_mutex`. Request B starts and sets `active_request_id = B`, `cancel_requested = false` under `cancel_mutex`. Delayed `cancel(A)` then acquires `cancel_mutex`, sees `active_request_id != A`, and does not set the flag. If `cancel(A)` acquired the lock before B activation, B's later activation resets the flag in the same critical section. Request B is unaffected in either ordering.

Request state cleanup occurs through the RAII `GenerationReset` on normal completion, cancellation return paths, engine error returns, and caught exceptions (`generate` catch blocks at `560-564`). No engine mutex is held during `on_delta` invocation (`539-545`), and callback exceptions return `Internal` with cleanup.

#### Test evidence
- `tests/integration/llama_cpp_engine_integration_test.cpp:107-158`: deterministic regression completes `req-old`, starts `req-new`, blocks `req-new` in its first-token callback until another thread calls `cancel("req-old")`, then verifies `req-new` completes successfully.
- Fresh local Adapter runs (Debug, Release, ASan-only) all passed 4/4; direct integration output included:
  `late-cancel-old status=0 output=[, there was a little girl named Lily. She loved to play]`.
- `tests/unit/llama_cpp_engine_unit_test.cpp:63-73,120-124` retain cancel-safe before/without-load checks.

#### Remaining concerns
- Same request ID reuse across different generations cannot be distinguished by `cancel(request_id)` (existing limitation L7). Unique request IDs are required for unambiguous late-cancel semantics. This does not affect the fixed distinct-ID late-cancel scenario.

### B-02: Load exception safety / transactional load

**Status: FIXED**

#### Source code evidence
- `engines/llama_cpp/src/llama_cpp_engine.cpp:242-367` (`load_model`):
  - Input validation at `243-248`; operation mutex and busy checks at `250-256`.
  - Local RAII owners: `loaded_model` (`267`), `context` (`312`), `probe_sampler` (`329`); all potentially throwing preparation occurs before commit.
  - `prepared_model_id = model.id` (`346`) and test stage hook (`348`) happen before ownership commit.
  - Commit block at `351-360` runs under `cancel_mutex` using noexcept operations: atomic store, `std::string::clear`/`swap`, `unique_ptr` move assignment, scalar assignment, final `loaded.store(true)`.
- Resource release order:
  - Local declaration order is model, context, probe sampler; stack unwinding destroys probe sampler, then context, then model (`267-341`).
  - `Impl` declares `model` before `context` (`234-235`), so destructor destroys context before model; `unload_model` explicitly calls `context.reset()` then `model.reset()` (`384-388`).
- Failure paths:
  - Before model acquisition: no owned resources (`261`).
  - After model acquisition: `loaded_model` RAII releases model (`278-283` and `362-366`).
  - After context creation: context revives before model on unwind.
  - Immediately before commit: probe sampler, context, model all released by RAII; no ownership transferred.
  - Commit phase has no throwing operation after model/context transfer, so the former `loaded == false` with transferred resources state cannot occur.
- Successful commit transfers each `unique_ptr` exactly once; moved-from locals are null.

#### Test-only hooks isolation
- Hooks are declared in private source header `engines/llama_cpp/src/llama_cpp_engine_test_hooks.h`, not in `engines/llama_cpp/include/edgemind/llama_cpp_engine.h`.
- `CMakeLists.txt:68-81` builds production `edgemind_llama_cpp` without test hook definitions.
- `CMakeLists.txt:84-110` builds `edgemind_llama_cpp_testable` with `EDGEMIND_LLAMA_CPP_TEST_HOOKS=1`, linked only to `llama_cpp_engine_unit_test`; integration test links production `edgemind_llama_cpp` (`113-115`).
- Verified from generated `flags.make`: production target contains no `EDGEMIND_LLAMA_CPP_TEST_HOOKS`; testable target contains `-DEDGEMIND_LLAMA_CPP_TEST_HOOKS=1`.
- Verified only `engines/llama_cpp/src/llama_cpp_engine.cpp` includes `<llama.h>`; public adapter header has no llama types/hooks.

#### Test evidence
- `tests/unit/llama_cpp_engine_unit_test.cpp:126-286`:
  - `test_load_exception_before_model_is_retryable` (`126-162`)
  - `test_load_exception_after_model_cleans_partial_resources` (`164-200`)
  - `test_load_exception_after_context_cleans_partial_resources_in_order` (`202-239`)
  - `test_load_exception_before_commit_leaves_engine_unloaded_and_retryable` (`241-286`)
- Each verifies `ErrorCode::Internal`, `is_loaded() == false`, `unload_model() == NotFound`, expected resource release order, and safe retry.
- Existing invalid-GGUF test (`90-118`) still verifies real llama.cpp load failure leaves engine unloaded.
- Fresh local unit test runs passed in Debug, Release, and ASan-only adapter configurations.

#### Remaining concerns
- Unit fault injection uses a test-only synthetic resource seam for deterministic exception stages; actual llama.cpp context/sampler allocation failure isn't directly injected. Real invalid-GGUF plus real-model load/unload/reload/ASan-only execution provide complementary evidence. No leak/double-free observed.

## C. Lifecycle Review

No new lifecycle defect found in EdgeMind-owned code.

- Runtime failed-unload followed by shutdown: `core/src/runtime.cpp:84-121` retains `engine_model_loaded_` on failed unload; `shutdown()` (`199-248`) makes at most one final unload attempt and transitions to `Stopped`. Covered by `tests/unit/runtime_lifecycle_test.cpp` tests `test_unload_failure_retains_tracking_and_retry`, `test_shutdown_after_failed_unload_single_retry`, `test_shutdown_races_failing_unload`.
- Concurrent shutdown and unload: Runtime serializes lifecycle ops and coordinates via condition variable; covered by `test_shutdown_while_unload_blocked`, `test_shutdown_while_load_blocked`, `test_concurrent_shutdown`, `test_repeated_shutdown`.
- Engine destructor resource cleanup: `LlamaCppEngine::~LlamaCppEngine()` defaulted (`llama_cpp_engine.cpp:240`), `Impl` owns model/context with `unique_ptr` custom deleters; reverse member order frees context before model. Runtime tests cover resource destruction after loaded/failed-load/unload-failure states (`test_resource_destruction_cleans_loaded_model`, `test_resource_failed_load_cleanup`, `test_resource_unload_failure_destructor_cleanup_scope`).
- Runtime shutdown/load/unload interactions: state transitions and lifecycle-op guards in `runtime.cpp:40-121,123-184,199-248`; tests cover load failure/exception cleanup and retry, shutdown after failed load, generate exception recovery, wrong model ID, duplicate load, unload during generation.
- Engine exceptions during generation: caught at `llama_cpp_engine.cpp:560-564`; `GenerationReset` cleans request state; Runtime maps exceptions at `runtime.cpp:149-153` and restores `ModelLoaded` or finishes shutdown teardown.
- Callback lifecycle/cancellation: callbacks invoked synchronously inside `generate` without engine mutex held (`539-545`); exceptions caught and mapped to `Internal`; Runtime callback reentrancy covered by `test_callback_reentrancy_and_lifetime`, cancellation by `test_cancel_during_generation` and adapter integration tests.
- Direct engine destruction concurrently with active `generate` remains caller-prohibited per ADR-0006; Runtime drains generation before engine destruction.

## D. Findings Table

No Critical or High findings in EdgeMind-owned code.

| ID | Severity | Category | File and function | Description | Evidence | Impact | Recommended action |
|---|---|---|---|---|---|---|---|
| F-01 | Medium | Sanitizer / third-party | llama.cpp `ggml/src/ggml-cpu/ops.cpp` during adapter integration | Historical Adapter ASan+UBSan and TSan integration aborts/races were not rerun for the Gate Fix and remain upstream/out of EdgeMind scope | `reports/day3-risks-and-limitations.md` M1; `reports/day3-implementation-report.md` section 11 and Gate Fix section 15 | Full-adapter sanitizer integration is unverified; required Adapter ASan-only gate passed | Isolate sanitizer instrumentation to EdgeMind targets or report/upstream track; explicitly record NOT RUN until rerun |
| F-02 | Medium | CI / platform validation | `.github/workflows/core-ci.yml`; whole working tree | GitHub CI, Linux, and ARM64 validation not executed; working tree uncommitted/unpushed | Local host is macOS x86_64; no GitHub run evidence available | Cross-platform/CI acceptance unproven | After human approval, commit/push on feature branch and run CI; verify Linux adapter and macOS arm64 |
| F-03 | Medium | Backend lifecycle | `ensure_backend_initialized` `engines/llama_cpp/src/llama_cpp_engine.cpp:125-128` | `llama_backend_init` uses process-global `std::call_once`; `llama_backend_free` not called; llama logging left on stderr | Source lines `125-128`; ADR-0008 process-global state decision; `reports/day3-risks-and-limitations.md` M4 | Backend state persists for process lifetime; noisy stderr output | Document for library consumers; add logger override if quiet logging required |
| F-04 | Low | Leak detection / environment | Local macOS ASan runs | LeakSanitizer unavailable locally; ASan executed with `detect_leaks=0` | Fresh ASan run environment; `reports/day3-risks-and-limitations.md` L4 | No local heap-leak proof; Linux CI leak detection unverified | Run Linux CI ASan with `detect_leaks=1`; keep local limitation documented |
| F-05 | Low | Cancellation API semantics | `cancel(request_id)` `engines/llama_cpp/src/llama_cpp_engine.cpp:567-577`; `generate` `422-434` | `cancel` identifies a generation only by `request_id`; reusing the same request ID for a later generation could let a delayed cancel match it | Source inspection; late-cancel regression uses distinct IDs `req-old`/`req-new` | Ambiguity only when caller reuses request IDs concurrently/sequentially | Callers must use unique request IDs per generation; keep limitation L7 documented |
| F-06 | Low | Test seam maintenance | `CMakeLists.txt:83-111`; `engines/llama_cpp/src/llama_cpp_engine_test_hooks.h` | Test-only hook globals are mutable non-atomic process state in `edgemind_llama_cpp_testable` | CMake/flags.make inspection: production target has no hook define; unit tests single-threaded; `reports/day3-risks-and-limitations.md` M3 | Maintenance/configuration risk if gate accidentally added to production target | Retain `EDGEMIND_LLAMA_CPP_TEST_HOOKS` on testable target only; review CMake changes |

## E. Test Matrix

| Test target | Build configuration | Local or CI | Result | Evidence | Missing validation |
|---|---|---|---|---|---|
| `runtime_contract_test`, `runtime_lifecycle_test` | Core Debug | Local | PASS (2/2) | Fresh `ctest` run, macOS x86_64 | CI/Linux/ARM64 |
| `runtime_contract_test`, `runtime_lifecycle_test` | Core Release | Local | PASS (2/2) | Fresh `ctest` run | CI/Linux/ARM64 |
| `runtime_contract_test`, `runtime_lifecycle_test` | Core ASan+UBSan Debug | Local | PASS (2/2) | Fresh `ctest` run with `detect_leaks=0` | Leak detection (LSan unavailable) |
| `runtime_contract_test`, `runtime_lifecycle_test` | Core TSan Debug | Local | PASS (2/2) | Fresh `ctest` run | CI/Linux TSan |
| `llama_cpp_engine_unit_test` | Adapter Debug (`EDGEMIND_WITH_LLAMA_CPP=ON`, pinned local llama.cpp) | Local | PASS | Fresh `ctest` run (part of 4/4) | CI/Linux/ARM64 |
| `llama_cpp_engine_unit_test` | Adapter Release | Local | PASS | Fresh `ctest` run (part of 4/4) | CI/Linux/ARM64 |
| `llama_cpp_engine_unit_test` | Adapter ASan-only Debug | Local | PASS | Fresh `ctest` run (part of 4/4) | ASan+UBSan/TSan unit rerun in this review |
| `llama_cpp_engine_integration_test` | Adapter Debug + real `stories260K.gguf` | Local | PASS | Fresh `ctest` and direct run; late-cancel status 0 | CI/Linux/ARM64 |
| `llama_cpp_engine_integration_test` | Adapter Release + real `stories260K.gguf` | Local | PASS | Fresh `ctest` 4/4 | CI/Linux/ARM64 |
| `llama_cpp_engine_integration_test` | Adapter ASan-only Debug + real GGUF | Local | PASS | Fresh `ctest` 4/4 with `detect_leaks=0` | LSan unavailable locally |
| `llama_cpp_engine_integration_test` | Adapter ASan+UBSan Debug | - | NOT RUN | Historical third-party `ops.cpp:9116` finding in reports; not rerun in Gate Fix | Must rerun or isolate instrumentation before claiming pass |
| `llama_cpp_engine_integration_test` | Adapter TSan Debug | - | NOT RUN | Historical third-party `ops.cpp:4292` race in reports; not rerun in Gate Fix | Must rerun or isolate instrumentation before claiming pass |
| GitHub Actions all jobs | CI | CI | NOT RUN | No GitHub run evidence; tree uncommitted/unpushed | Push and execute CI |

### Commands executed in this review (macOS x86_64)

Core:
```bash
cmake -S . -B <tmp>/review-builds/debug -DCMAKE_BUILD_TYPE=Debug -DEDGEMIND_BUILD_TESTS=ON
cmake --build <tmp>/review-builds/debug --parallel
ctest --test-dir <tmp>/review-builds/debug --output-on-failure
# Release analogous; ASan+UBSan with -fsanitize=address,undefined flags;
# TSan with -fsanitize=thread flags.
```

Adapter:
```bash
cmake -S . -B <tmp>/debug-llama -DCMAKE_BUILD_TYPE=Debug -DEDGEMIND_BUILD_TESTS=ON \
  -DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned llama.cpp v1.3.0>
cmake --build <tmp>/debug-llama --parallel
EDGEMIND_TEST_MODEL_PATH=<stories260K.gguf> ctest --test-dir <tmp>/debug-llama --output-on-failure
# Release analogous with -DCMAKE_BUILD_TYPE=Release.
# ASan-only Debug with -fsanitize=address and ASAN_OPTIONS=detect_leaks=0:halt_on_error=1.
```

Observed fresh results:
- Core Debug/Release/ASan+UBSan/TSan: 100% tests passed (2/2 each).
- Adapter Debug/Release/ASan-only with real model: 100% tests passed (4/4 each).
- Direct integration output:
  - `generate#1 status=0 ...`
  - `cancel status=7 ...`
  - `generate#2-after-cancel status=0 ...`
  - `generate#3-after-reload status=0 ...`
  - `late-cancel-old status=0 output=[, there was a little girl named Lily. She loved to play]`
  - `runtime-generate status=0 ...`
  - `llama_cpp_engine_integration_test: all checks passed`

## F. Risk Register

`reports/day3-risks-and-limitations.md` was inspected and remains valid. No unresolved risk was removed. Mapping to current findings:

- M1 third-party llama.cpp sanitizer findings -> F-01 (still open/unverified for Gate Fix)
- M2 CI/Linux/ARM64 validation unavailable -> F-02
- M3 test-only fault-injection seam -> F-06 (production isolation verified)
- M4 process-global backend lifecycle -> F-03
- L1 CPU-only / 2048-token cap -> accepted limitation (unchanged)
- L2 no chat template rendering -> accepted limitation (unchanged)
- L3 strict prompt+max_tokens validation -> accepted limitation (unchanged)
- L4 LeakSanitizer unavailable locally -> F-04
- L5 uncommitted working tree -> preserved per instruction
- L6 test model provenance/licensing note -> accepted caveat (model external, not committed)
- L7 same request ID reuse semantics -> F-05

No new Medium or High risk requiring revision to the register was identified beyond the existing entries. F-06 is a low test-maintenance note and is already covered by M3.

## G. Day 4 Readiness

**CONDITIONAL GO**

Allowed:
- Begin Day 4 design/prototyping on the existing branch after explicit human approval, preserving the current working tree and avoiding changes to the fixed cancel/load transaction semantics.
- Continue local validation on macOS x86_64.

Must be completed before considering this work merge/release ready:
1. Commit/push the Day 2 + Day 3 changes on the feature branch (after human approval) and execute GitHub Actions, including Linux adapter and macOS arm64 CI.
2. Decide and execute Adapter ASan+UBSan/TSan strategy: isolate sanitizer instrumentation to EdgeMind targets or rerun/document upstream findings; do not mark full-adapter sanitizer pass without evidence.
3. Run leak detection on a supported environment (Linux CI `detect_leaks=1`) and record results.
4. Keep request ID uniqueness and process-global backend/logging limitations documented for Day 4 API consumers.

## Review Conclusion

- B-01: **FIXED**
- B-02: **FIXED**
- Remaining blockers: none in EdgeMind-owned Day 3 adapter code; remaining items are unverified CI/platform/sanitizer scope and documented limitations.
- Final gate decision: **PASS_WITH_WARNINGS**
- Day 4: **CONDITIONAL GO**

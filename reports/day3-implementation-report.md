# Day 3 — llama.cpp Engine Adapter Implementation Report

Date: 2026-12-31
Branch: `feature/runtime-lifecycle-hardening` (base HEAD `c59065f`; Day 2 + Day 3 uncommitted working tree; no commit/push performed)

## 1. Day 2 compatibility gate
- Added R-01 deterministic failed-unload racing shutdown test (`test_shutdown_races_failing_unload`) and R-02 resource tracker tests covering loaded-resource destruction cleanup, partial load cleanup (returned failure + exception), unload-failure retention + destructor cleanup, no double release, and cleanup ordering.
- Ran existing Debug and Release Core tests on current tree: both 2/2 passed (including all Day 1/Day 2 + gate tests).
- No Runtime behavior defect found; no Runtime changes beyond Day 2 work in this gate.

## 2. R-01 / R-02 status
- **R-01**: FIXED — deterministic test passed (blocked unload fails, concurrent shutdown waits, sequential retry unload once, no overlap, final `Stopped`, repeated shutdown no retry).
- **R-02**: FIXED (mock/resource tracker level) — destructor cleanup, partial cleanup, retained tracking on failure, no double-free, cleanup ordering verified. Actual llama.cpp cleanup validated by successful load/generate/unload/reload/destroy runs and ASan-only run; LeakSanitizer unavailable locally and third-party sanitizer findings noted.

## 3. Adapter architecture
- `engines/llama_cpp/include/edgemind/llama_cpp_engine.h`: PIMPL `LlamaCppEngine` implementing `IInferenceEngine`; no llama.h exposure.
- `engines/llama_cpp/src/llama_cpp_engine.cpp`: only file including `<llama.h>`; RAII model/context/sampler/batch; transactional load; persistent model+context, per-generation sampler+batch; KV memory cleared per request; CPU-only; cancellation via atomic flag + abort callback; generation releases engine operation mutex before callbacks; callback exceptions mapped to `Internal`.
- CMake option `EDGEMIND_WITH_LLAMA_CPP` default OFF; `EDGEMIND_LLAMA_CPP_SOURCE_DIR` optional local pin; FetchContent otherwise. Core builds unchanged with OFF.
- New docs: ADR-0008; updated README, ARCHITECTURE, API_CONTRACTS, THIRD_PARTY_NOTICES, DEPENDENCY_INVENTORY; CI adds Linux `llama-cpp-adapter` job.

## 4. llama.cpp version and revision
- Release tag `v1.3.0`, commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a` (MIT), observed `ggml commit: f1abd29bc` in configure output. Fetched via CMake FetchContent release tag (not moving branch).

## 5. Files changed / added
Modified:
- `.github/workflows/core-ci.yml` (Day 2 sanitizer jobs preserved + `llama-cpp-adapter` job)
- `CMakeLists.txt` (optional adapter target/tests)
- `README.md`, `THIRD_PARTY_NOTICES.md`
- `docs/ARCHITECTURE.md`, `docs/API_CONTRACTS.md`, `docs/DEPENDENCY_INVENTORY.md`
- Day 2 files preserved: `core/include/edgemind/engine.h`, `core/src/runtime.cpp`, `docs/ADR/0006...`, `tests/unit/runtime_contract_test.cpp`, `tests/unit/runtime_lifecycle_test.cpp` (gate tests added)

Added:
- `docs/ADR/0007-...`, `docs/ADR/0008-llama-cpp-engine-adapter.md` (ADR-0007 from Day 2 preserved)
- `engines/llama_cpp/include/edgemind/llama_cpp_engine.h`
- `engines/llama_cpp/src/llama_cpp_engine.cpp`
- `tests/unit/llama_cpp_engine_unit_test.cpp`
- `tests/integration/llama_cpp_engine_integration_test.cpp`
- `tests/unit/test_check.h` (Day 2 preserved)
- `reports/day2-runtime-validation.md` (preserved), `reports/day3-adapter-design.md`, this report
- `notes/day3-regression/` evidence package (ignored)

## 6. Build results (locally executed, macOS x86_64, AppleClang 17.0.0, CMake 3.20.3)
- Core-only OFF Debug: build success, tests 2/2 passed.
- Core-only OFF Release: build success, tests 2/2 passed.
- Adapter ON Debug (FetchContent v1.3.0): build success (incl. llama.cpp), tests 4/4 passed with model.
- Adapter ON Release (FetchContent v1.3.0): build success, tests 4/4 passed with model.
- Local pin via `EDGEMIND_LLAMA_CPP_SOURCE_DIR` also built successfully.
- Release `CHECK` active proof from Day 2 preserved; adapter tests use shared `CHECK`.

## 7. Unit test results
`llama_cpp_engine_unit_test`: passed Debug/Release (initial state, unload/generate before load, cancel safe, empty/missing path `InvalidArgument`, invalid GGUF `ModelLoadFailed`, no callback on failure, destruction). Gate-fix additions: controlled load-stage exception injection tests covering failure before model acquire, after model acquire, after context create, and before commit; each verifies `Internal`, `is_loaded() == false`, `unload_model() == NotFound`, partial resource cleanup order (context before model), and safe retry. Hooks live in a private source header and are compiled only into a test-only static library when `EDGEMIND_BUILD_TESTS`; not exposed in the public header/API.

## 8. Real GGUF inference results (locally executed, not CI)
Model: `stories260K.gguf`, 1.1 MB, SHA-256 `270cba1bd5109f42d03350f60406024560464db173c0e387d91f0426d3bd256d`, downloaded to temp outside repo, not committed.
Actual integration output:
- generate#1 status=0 output `[, there was a little girl named Lily. She loved to play]`
- cancel status=7 (`Cancelled`) tokens_before_cancel `[,]`
- generate#2-after-cancel status=0 output `[, there was a little girl]`
- generate#3-after-reload status=0 output `[, there was a little girl]`
- Runtime+LlamaCppEngine runtime-generate status=0 output `[, there was a little girl]`
- Unload ok; repeated unload `NotFound`; reload ok; engine destruction clean.
Without `EDGEMIND_TEST_MODEL_PATH`, CTest reports integration test `Skipped` (exit 77), not passed.

## 9. Cancellation results
Deterministic integration cancellation: callback blocks after first token while another thread calls `cancel`; generation returns `Cancelled` (code 7); subsequent generation succeeds; Real inference test passed.
Gate-fix regression: deterministic late-cancel test completes `req-old`, starts `req-new`, blocks `req-new` in its first token callback until another thread calls `cancel("req-old")`; `req-new` completes successfully (status 0), proving the stale cancel does not cancel the new request.

## 10. Resource ownership and destruction
Model/context owned persistently with context freed before model; sampler/batch per-generation RAII; transactional load cleanup; destructor cleanup verified with ResourceTrackingEngine tests and real model reload/destroy under ASan-only.

## 11. Sanitizer results (local macOS x86_64)
- Core OFF ASan+UBSan: 2/2 passed (`detect_leaks=0`; LSan unsupported on macOS).
- Core OFF TSan: 2/2 passed.
- Adapter ON ASan-only with real model: 4/4 passed.
- Adapter ON ASan+UBSan: 3/4 passed; integration aborts on third-party llama.cpp `ggml/src/ggml-cpu/ops.cpp:9116` UB.
- Adapter ON TSan: 3/4 passed; integration aborts on third-party `ops.cpp:4292` data race.
- CI sanitizer/adapter jobs not executed on GitHub (uncommitted/unpushed).

## 12. Remaining risks
- Third-party llama.cpp sanitizer findings during inference (not EdgeMind adapter code; upstream/out of scope).
- Linux/arm64 adapter builds and CI unverified; local only x86_64.
- No context/sampler allocation-failure injection tests.
- Process-global backend initialized once, not freed; llama logs on stderr.
- CPU-only, 2048-token context cap, no chat templates, strict prompt+max_tokens context check.
- LeakSanitizer unavailable locally.
- Day 2 + Day 3 changes uncommitted/unpushed.

## 13. Public API / ABI impact
No Core public method signature/enum changes. Engine interface comments only (Day 2). Adapter adds its own public header with PIMPL. No llama.cpp types in Core/API.

## 14. Evidence package location
`notes/day3-regression/` (README, git status/summary/diff patch, Debug/Release build/test logs, adapter test inventory, integration results, resource ownership review, sanitizer status, architecture review, risks/limitations).

## 15. Day 3 Gate Fix (2026-01-01)
Branch: `feature/runtime-lifecycle-hardening`, same uncommitted Day 2 + Day 3 working tree; no commit/push performed.

### Task A — cross-request cancel race
- `LlamaCppEngine::cancel()` now checks `request_id == active_request_id` and stores `cancel_requested = true` in the same `cancel_mutex` critical section.
- Generation start copies `request_id` before mutating engine state, then sets `active_request_id` and stores `cancel_requested = false` in the same `cancel_mutex` critical section.
- `unload_model()` clears `active_request_id` and `cancel_requested` in one `cancel_mutex` critical section.
- `GenerationReset` now uses the consistent lock order `operation_mutex -> cancel_mutex` (matching load/unload/generation setup) and never holds `cancel_mutex` while acquiring `operation_mutex`; `cancel()` takes only `cancel_mutex`. No deadlock cycle exists.
- `IInferenceEngine` / adapter public header unchanged.
- Added deterministic integration regression `test_late_cancel_of_old_request_does_not_cancel_new_request`.

### Task B — transactional `load_model`
- All potentially throwing preparation (`std::string prepared_model_id = model.id`, stage hooks) now runs before resource commit.
- Commit phase runs under `cancel_mutex` using only noexcept operations: atomic store, string `clear`/`swap`, `unique_ptr` move assignment, scalar assignment. No exception can occur after `model`/`context` ownership transfers, so no `loaded == false` with transferred resources state remains.
- On any failure/exception before commit, local RAII objects release probe sampler, context, then model; engine stays unloaded and retry is safe.
- Impl member declaration order (`model` then `context`) and explicit unload order (`context.reset()` then `model.reset()`) guarantee context is always freed before model.
- Added private test seam (`engines/llama_cpp/src/llama_cpp_engine_test_hooks.h`) compiled only into `edgemind_llama_cpp_testable` when `EDGEMIND_BUILD_TESTS`; public API/header unchanged. Supports stage exception injection, synthetic resource acquisition, and resource-release observation for unit tests.

### Gate-fix verification commands and actual results (macOS x86_64, AppleClang 17.0.0 / CMake 3.20.3)
- Core Debug: `cmake -S . -B <tmp>/review-builds/debug -DCMAKE_BUILD_TYPE=Debug -DEDGEMIND_BUILD_TESTS=ON`; `cmake --build <dir> --parallel`; `ctest --test-dir <dir> --output-on-failure` → build success, 2/2 passed.
- Core Release: analogous `-DCMAKE_BUILD_TYPE=Release` → build success, 2/2 passed.
- Core ASan+UBSan: Debug + `-DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"` + linker flags; `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1` → build success, 2/2 passed.
- Core TSan: Debug + `-fsanitize=thread` flags; `TSAN_OPTIONS=halt_on_error=1:second_deadlock_stack=1` → build success, 2/2 passed.
- Adapter Debug (local pinned llama.cpp source `v1.3.0`): `-DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pin>` + `EDGEMIND_TEST_MODEL_PATH=<stories260K.gguf>` → build success, 4/4 passed.
- Adapter Release: same with `-DCMAKE_BUILD_TYPE=Release` → build success, 4/4 passed with real model.
- Adapter ASan-only: Debug + `-fsanitize=address` + `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` + real model → build success, 4/4 passed.
- Real GGUF integration output includes `late-cancel-old status=0 output=[, there was a little girl named Lily. She loved to play]` and all checks passed.
- Not rerun in this gate: Adapter ASan+UBSan and TSan full integration (known third-party llama.cpp findings from section 11 remain); CI/Linux/arm64 remain unverified.

## Final status
**READY_WITH_WARNINGS**

Day 3 gate fixes complete: cross-request late cancel regression passes and `load_model` failure/exception cleanup + retry are deterministically tested. Adapter successfully loads and executes a real GGUF model with cancellation/reload/Runtime integration, and all P1 gates pass locally; warnings remain third-party llama.cpp sanitizer findings, unexecuted CI/Linux/arm64 validation, and process-global backend lifecycle notes.

# Day 4 — macOS Local-first Inference Runtime Integration Implementation Report

Date: 2026-01-01
Branch: `feature/runtime-lifecycle-hardening`
Base commit for Day 4: `98acada` (`Integrate llama.cpp adapter and harden engine lifecycle`; Day 2 + Day 3 working tree committed after human approval)
Day 4 changes: uncommitted working tree (no Day 4 commit/push/merge performed)

## 1. What was implemented

A minimal real macOS local inference workflow using the existing public APIs:

1. `Runtime` initialized with `LlamaCppEngine` through `std::unique_ptr<IInferenceEngine>`.
2. Load a real local GGUF model (`--model <path>` or `EDGEMIND_TEST_MODEL_PATH`).
3. Query Runtime state and engine loaded state.
4. Submit a generation request and receive synchronous streaming token callbacks.
5. Print generated text and callback count.
6. Cancel an active generation deterministically from a separate thread through `Runtime::cancel`.
7. Confirm `ErrorCode::Cancelled` and `RuntimeState::ModelLoaded`.
8. Submit a new generation request with a unique request ID after cancellation.
9. Unload the model (`Ready`, engine `is_loaded() == false`).
10. Reload the model (`ModelLoaded`, engine `is_loaded() == true`).
11. Generate again after reload.
12. Shut down Runtime, verify `Stopped` and engine `is_loaded() == false`, verify repeated shutdown is idempotent, and verify no late callback.
13. Every generation failure, callback exception, and load failure returns clear diagnostics / non-zero exit where applicable.

The example calls only public `Runtime` lifecycle/generation/cancel APIs for the primary workflow. A raw `LlamaCppEngine*` is kept solely to verify `is_loaded()` after shutdown/unload; it does not bypass Runtime for operations.

## 2. Files added and modified

Added:
- `examples/macos_local_runtime/main.cpp`
- `tests/integration/day4_macos_local_runtime_integration_test.cpp`
- `reports/day4-design.md`
- `reports/day4-implementation-report.md`
- `reports/day4-risks-and-limitations.md`

Modified:
- `CMakeLists.txt`: added `edgemind_macos_local_runtime` executable target and `day4_macos_local_runtime_integration_test` CTest target when `EDGEMIND_WITH_LLAMA_CPP=ON` / tests enabled.
- `README.md`: added Day 4 macOS local inference example build/run instructions and test-model requirement.

Preserved:
- All Day 2/Day 3 code, tests, ADRs, reports, and B-01/B-02 synchronization/ownership semantics were not modified.
- No existing reports were overwritten.

## 3. Public API changes

None. No changes to `Runtime`, `IInferenceEngine`, `LlamaCppEngine`, `Status`, `ErrorCode`, `RuntimeState`, or public headers. No llama.cpp types are exposed in public headers. No public async API, HTTP server, session, or multi-model API was added.

## 4. Architecture / threading assumptions

- Main thread owns `Runtime`, lifecycle calls, and synchronous `generate` calls.
- `Runtime::generate` invokes synchronous token callbacks on the main/generating thread; no engine mutex is held during callbacks.
- Cross-thread cancellation runs on a dedicated `std::thread` synchronized with the callback using mutex + condition variable; cancellation thread is joined before subsequent operations/shutdown.
- `Runtime` serializes lifecycle operations and shutdown waits for active work; engine ownership stays with Runtime until after shutdown drains and Runtime destruction releases the engine.
- `LlamaCppEngine` remains CPU-only, retains the 2048-token context cap, strict prompt+max_tokens validation (no silent truncation), context-before-model release order, transactional load semantics, and late-cancel protection.

## 5. Build configurations and actual results (macOS x86_64, AppleClang 17.0.0 / CMake 3.20.3)

Core Debug:
```bash
cmake -S . -B <tmp>/review-builds/debug -DCMAKE_BUILD_TYPE=Debug -DEDGEMIND_BUILD_TESTS=ON
cmake --build <tmp>/review-builds/debug --parallel
ctest --test-dir <tmp>/review-builds/debug --output-on-failure
```
Result: build success; **2/2 tests passed**.

Core Release:
```bash
cmake -S . -B <tmp>/review-builds/release -DCMAKE_BUILD_TYPE=Release -DEDGEMIND_BUILD_TESTS=ON
cmake --build <tmp>/review-builds/release --parallel
ctest --test-dir <tmp>/review-builds/release --output-on-failure
```
Result: build success; **2/2 tests passed**.

Adapter Debug (local pinned llama.cpp `v1.3.0`, source dir provided):
```bash
cmake -S . -B <tmp>/day3-build/debug-llama -DCMAKE_BUILD_TYPE=Debug \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned llama.cpp checkout>
cmake --build <tmp>/day3-build/debug-llama --parallel
EDGEMIND_TEST_MODEL_PATH=<stories260K.gguf> ctest --test-dir <tmp>/day3-build/debug-llama --output-on-failure
```
Result: build success; **5/5 tests passed** (including new `day4_macos_local_runtime_integration_test`).

Adapter Release:
```bash
cmake -S . -B <tmp>/day3-evidence/release-llama -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned llama.cpp checkout>
cmake --build <tmp>/day3-evidence/release-llama --parallel
EDGEMIND_TEST_MODEL_PATH=<stories260K.gguf> ctest --test-dir <tmp>/day3-evidence/release-llama --output-on-failure
```
Result: build success; **5/5 tests passed** (including new Day 4 integration test).

Adapter ASan-only / ASan+UBSan / TSan for Day 4: **NOT RUN** in Day 4. Day 3 historical results and third-party llama.cpp sanitizer findings remain documented separately; no claim of adapter sanitizer pass is made here.

## 6. Test results

Day 4 integration test `day4_macos_local_runtime_integration_test` covers:
- Full Runtime + `LlamaCppEngine` workflow: Created -> load -> ModelLoaded -> generate with streaming callback -> callback exception recovery (`Internal`, state returns `ModelLoaded`) -> cross-thread cancellation (`Cancelled`, state `ModelLoaded`) -> generate after cancel -> unload (`Ready`, engine unloaded, repeated unload `NotFound`) -> reload -> generate after reload -> shutdown (`Stopped`, engine unloaded, no late callback) -> repeated shutdown idempotent -> generate after shutdown returns `Busy`.
- Failure cases: unload before load (`NotFound`); missing model path (`InvalidArgument`, state `Error`, no tracking, retry valid model succeeds); invalid GGUF placeholder (`ModelLoadFailed`, state `Error`, no tracking, retry valid model succeeds); shutdown cleanup.
- Direct execution with real model stdout:
  - `day4 runtime cancel status=7 tokens_before_cancel=[,]`
  - `day4_macos_local_runtime_integration_test: all checks passed`

Existing Core lifecycle tests remain green and cover mock-engine failure cases not directly injectable through the real llama adapter: unload failure retention/retry, failed-unload shutdown, load/unload blocking races, concurrent/repeated shutdown, callback reentrancy/lifetime, engine exception mapping, and resource destruction cleanup.

## 7. Example executable evidence

Build: `edgemind_macos_local_runtime` target compiled in adapter Debug and Release builds.

Real model run (both env var and `--model` argument produced equivalent success):
```text
initial state=0
loaded state=2 engine_is_loaded=1
, there was a little girl named Lily. She loved to play
generate#1 ok chunks=16 state=2
cancelled status=7 output=[,] state=2
generate#2 ok output=[, there was a little girl] state=2
unloaded state=1 engine_is_loaded=0
reloaded state=2 engine_is_loaded=1
generate#3 ok output=[, there was a little girl] state=2
shutdown state=5 engine_is_loaded=0 repeated_shutdown_state=5
day4 local runtime example: all steps passed
```

Model: `stories260K.gguf` (external temp file, SHA-256 `270cba1bd5109f42d03350f60406024560464db173c0e387d91f0426d3bd256d`), not committed; no download behavior added.

Failure behavior:
- Missing model argument/env: prints `Missing model path. Set EDGEMIND_TEST_MODEL_PATH or pass --model <path-to-gguf>.`, exit 2.
- Missing file: `load_model failed: code=1 message=[Model file does not exist or is not readable]`, exit 1.
- Invalid GGUF file: `load_model failed: code=5 message=[Failed to load GGUF model]` (with llama.cpp diagnostics on stderr), exit 1.

## 8. Cancellation / callback evidence

- Example and Day 4 integration test block the first-token callback until a separate thread calls `Runtime::cancel("...")`, then verify `ErrorCode::Cancelled` (code 7) and `RuntimeState::ModelLoaded`.
- Subsequent generation with a new unique request ID succeeds after cancellation.
- Callback exception in Day 4 integration returns `ErrorCode::Internal` and leaves Runtime `ModelLoaded`, followed by successful cancellation/generation paths.
- Callback count does not increase after `generate` returns or after shutdown; existing Core callback lifetime/reentrancy test remains passing.

## 9. Shutdown and resource cleanup evidence

- Example/integration verify after `Runtime::shutdown()`: `RuntimeState::Stopped`, `LlamaCppEngine::is_loaded() == false` (while engine still owned by Runtime), repeated `shutdown()` stays `Stopped` and remains unloaded, and post-shutdown generation returns `Busy`.
- Runtime destructor runs `shutdown()` before engine destruction; `LlamaCppEngine` destructor releases model/context via RAII (context before model).
- Real model unload/reload/shutdown/destroy executed repeatedly in Debug and Release without crash/leak assertions under local execution; LeakSanitizer remains unavailable locally.

## 10. Self-review gate decision

**PASS_WITH_WARNINGS**

**Day 5 readiness: CONDITIONAL GO**

Day 4 functionality and required local Core/Adapter Debug/Release real-GGUF gates pass. Warnings remain: GitHub CI/Linux/ARM64 unverified, Day 4 Adapter ASan-only/ASan+UBSan/TSan not rerun, historical third-party llama.cpp sanitizer findings remain, LeakSanitizer unavailable locally, process-global backend/logging limitations, and Day 4 changes are uncommitted pending human review.

Recommended next action: human review of Day 4 diff/reports; after approval commit/push on the feature branch and validate CI before expanding scope.

## 11. F-D4-01 Gate Fix (2026-01-01)

### Defect and root cause
- **F-D4-01**: `CMakeLists.txt` linked `edgemind_macos_local_runtime` to `Threads::Threads`, but `find_package(Threads REQUIRED)` ran only inside `if(EDGEMIND_BUILD_TESTS)`. Configuring `/DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF` failed at `add_executable(edgemind_macos_local_runtime ...)` because `Threads::Threads` was undefined.

### Exact CMake correction
- Moved Threads discovery to a feature-conditional block before the tests block:
  ```cmake
  if(EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP)
      find_package(Threads REQUIRED)
  endif()
  ```
- Removed the now-redundant `find_package(Threads REQUIRED)` from inside `if(EDGEMIND_BUILD_TESTS)`.
- Core-only tests-disabled builds (`EDGEMIND_BUILD_TESTS=OFF`, `EDGEMIND_WITH_LLAMA_CPP=OFF`) do not discover Threads or llama.cpp.

### Actual verification results (macOS x86_64, CMake 3.20.3, AppleClang 17.0.0)
- Test A — Core-only Debug tests ON (`core-debug`): configure/build success; **2/2 tests passed**.
- Test B — Core-only Release tests OFF (`core-no-tests`): configure/build success; no llama.cpp involved.
- Test C — Adapter Release tests OFF (`adapter-no-tests`, pinned local llama.cpp v1.3.0): configure/build success; `edgemind_llama_cpp` and `edgemind_macos_local_runtime` built; no test executables built; no `EDGEMIND_LLAMA_CPP_TEST_HOOKS` in production/example `flags.make`; real GGUF example run passed all steps including cancel (status 7), unload/reload, repeated shutdown.
- Test D — Adapter Debug tests ON + real GGUF: **5/5 passed**.
- Test E — Adapter Release tests ON + real GGUF: **5/5 passed**.

F-D4-01 status: **FIXED**. No Runtime, IInferenceEngine, adapter, public API, or test logic was modified. Remaining risks in `reports/day4-risks-and-limitations.md` are unchanged.

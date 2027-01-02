# Day 4 Gate Fix Report — F-D4-01

Date: 2026-01-01
Branch: `feature/runtime-lifecycle-hardening`
Base commit: `98acada Integrate llama.cpp adapter and harden engine lifecycle`
Working tree state: Day 4 changes remain uncommitted; no commit/push/merge performed

## 1. Original defect
Independent Day 4 review finding **F-D4-01 (High)**:
- Configuring adapter mode with tests disabled failed because the new example target linked `Threads::Threads` while `find_package(Threads REQUIRED)` ran only when `EDGEMIND_BUILD_TESTS` was ON.
- Observed error:
  ```text
  CMake Error at CMakeLists.txt:83 (add_executable):
    Target "edgemind_macos_local_runtime" links to target "Threads::Threads"
    but the target was not found.
  ```
- Regression relative to `98acada`, where no target outside `EDGEMIND_BUILD_TESTS` referenced `Threads::Threads`.

## 2. Root cause
- `CMakeLists.txt` had `find_package(Threads REQUIRED)` inside `if(EDGEMIND_BUILD_TESTS)`.
- Day 4 added `edgemind_macos_local_runtime` under `if(EDGEMIND_WITH_LLAMA_CPP)` with `target_link_libraries(... PRIVATE edgemind_llama_cpp Threads::Threads)`.
- Day 4 integration tests also linked `Threads::Threads`, but they are nested inside the tests block so they were covered when tests were ON.
- With `EDGEMIND_BUILD_TESTS=OFF` and `EDGEMIND_WITH_LLAMA_CPP=ON`, the example target was enabled without the imported Threads target.

## 3. Files modified
- `CMakeLists.txt` (only production/build system file changed)
- `reports/day4-implementation-report.md`
- `reports/day4-risks-and-limitations.md`
- `reports/day4-gate-fix-report.md` (this report)

Not modified: Runtime, IInferenceEngine, llama.cpp adapter implementation, public headers/APIs, tests, README, Day 2/3 history or reports. No commit/push/merge.

## 4. Exact CMake changes
Before:
```cmake
if(EDGEMIND_BUILD_TESTS)
    enable_testing()
    find_package(Threads REQUIRED)
    add_executable(runtime_contract_test tests/unit/runtime_contract_test.cpp)
```

After:
```cmake
if(EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP)
    find_package(Threads REQUIRED)
endif()

if(EDGEMIND_BUILD_TESTS)
    enable_testing()
    add_executable(runtime_contract_test tests/unit/runtime_contract_test.cpp)
```

Rationale:
- Every target that can link `Threads::Threads` (Core tests when tests ON, adapter tests when adapter+tests ON, example when adapter ON) is covered.
- Core-only tests-disabled builds do not call `find_package(Threads)` and remain isolated from llama.cpp.
- No target/dependency was added to Core; no duplicate target definitions; production/test-hook isolation is unchanged.

## 5. Executed commands and actual results

Environment: macOS x86_64, AppleClang 17.0.0, CMake 3.20.3.
Pinned llama.cpp source: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/llama.cpp-src`
External test model: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/models/stories260K.gguf`
Build root: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/day4-gate-fix`

### Test A — Core-only, tests enabled
```bash
cmake -S . -B <root>/core-debug -DCMAKE_BUILD_TYPE=Debug \
  -DEDGEMIND_WITH_LLAMA_CPP=OFF -DEDGEMIND_BUILD_TESTS=ON
cmake --build <root>/core-debug --parallel
ctest --test-dir <root>/core-debug --output-on-failure
```
Result: configure success; build success; **2/2 tests passed** (`runtime_contract_test`, `runtime_lifecycle_test`).

### Test B — Core-only, tests disabled
```bash
cmake -S . -B <root>/core-no-tests -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_WITH_LLAMA_CPP=OFF -DEDGEMIND_BUILD_TESTS=OFF
cmake --build <root>/core-no-tests --parallel
```
Result: configure success; `edgemind_core` built; no llama.cpp required.

### Test C — Adapter enabled, tests disabled (mandatory regression)
```bash
cmake -S . -B <root>/adapter-no-tests -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <root>/adapter-no-tests --parallel
```
Result:
- Configure succeeded (no missing `Threads::Threads` error).
- `edgemind_core`, llama.cpp pinned v1.3.0, `edgemind_llama_cpp`, and `edgemind_macos_local_runtime` built successfully.
- Only executable found: `<root>/adapter-no-tests/edgemind_macos_local_runtime`; no test targets were built.
- `flags.make` for `edgemind_llama_cpp` and `edgemind_macos_local_runtime` contains no `EDGEMIND_LLAMA_CPP_TEST_HOOKS`.

Actual example execution:
```bash
EDGEMIND_TEST_MODEL_PATH=<model> \
  <root>/adapter-no-tests/edgemind_macos_local_runtime
```
Output:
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
Exit status: 0.

### Test D — Adapter Debug, tests enabled
```bash
cmake -S . -B <existing-debug-build> -DCMAKE_BUILD_TYPE=Debug \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <existing-debug-build> --parallel
EDGEMIND_TEST_MODEL_PATH=<model> ctest --test-dir <existing-debug-build> --output-on-failure
```
Result: build success; **5/5 passed**.

### Test E — Adapter Release, tests enabled
```bash
cmake -S . -B <existing-release-build> -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <existing-release-build> --parallel
EDGEMIND_TEST_MODEL_PATH=<model> ctest --test-dir <existing-release-build> --output-on-failure
```
Result: build success; **5/5 passed**.

## 6. Core-only isolation verification
- Core-only OFF Debug tests ON: configure/build/tests succeeded without llama.cpp source or adapter targets.
- Core-only OFF Release tests OFF: only `edgemind_core` built; no `find_package(Threads)` call required; no llama.cpp dependency.
- Conditional `find_package(Threads REQUIRED)` is gated by `EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP`, so Core-only tests-disabled builds stay free of extra discovery/dependency.

## 7. Adapter tests-disabled verification
- Configuration succeeds with `-DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF`.
- Production adapter and example build successfully; `Threads::Threads` resolved.
- No test-only targets (`llama_cpp_engine_unit_test`, `llama_cpp_engine_integration_test`, `day4_macos_local_runtime_integration_test`) and no `edgemind_llama_cpp_testable` built.
- No `EDGEMIND_LLAMA_CPP_TEST_HOOKS` define in production adapter or example compile flags.

## 8. Real GGUF example execution evidence
- Model: external `stories260K.gguf`, not committed, no download behavior introduced.
- Example loaded model, streamed tokens, cancelled from another thread (status 7 `Cancelled`), generated after cancellation, unloaded (state `Ready`, engine unloaded), reloaded (state `ModelLoaded`, engine loaded), generated again, shut down to `Stopped` with engine unloaded, repeated shutdown idempotent, all steps passed.

## 9. Remaining risks
Unchanged from `reports/day4-risks-and-limitations.md`:
- GitHub CI, Linux, ARM64 not executed.
- Adapter ASan+UBSan/TSan not rerun for Day 4 (historical third-party llama.cpp findings remain separate; reviewer Day 4 review recorded ASan-only pass but this gate fix did not rerun sanitizers).
- Local macOS LeakSanitizer unavailable (`detect_leaks=0` not claimed here).
- Process-global llama backend lifecycle and stderr logging.
- CPU-only, 2048-token context cap, no chat template rendering.
- Unique request ID requirement and test model licensing/provenance restrictions.
- Day 4 changes remain uncommitted pending human review.

## 10. F-D4-01 status
**FIXED**

All mandatory Tests A–E passed, including the mandatory Test C adapter tests-disabled configure/build and real-GGUF example execution. F-D4-01 is closed in the Day 4 risk register; unrelated risks remain open.

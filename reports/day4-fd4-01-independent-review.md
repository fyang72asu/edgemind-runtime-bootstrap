# Independent Review — Day 4 Gate Fix F-D4-01

Date: 2026-01-01
Reviewer role: independent senior C++ / CMake build-system reviewer
Repository: `edgemind-runtime-bootstrap`
Branch: `feature/runtime-lifecycle-hardening`
Review target: corrective fix for F-D4-01 (missing `Threads::Threads` when tests are disabled)
Review mode: read-only review; no source, test, CMake, README, or Git-history modification was made except creating this report

## 1. Review scope

Scope was limited to verifying whether F-D4-01 is fixed by the reported `CMakeLists.txt` change, whether Core-only isolation is preserved, whether production/test-hook isolation is preserved, whether the working tree contains only intended Day 4 changes plus documentation updates, and whether the gate-fix/test reports accurately distinguish executed versus unexecuted validation.

Not in scope: Day 4 functional redesign, Day 5 work, sanitizer reruns, CI execution, or committing/pushing.

## 2. Git state and working-tree integrity

Observed before creating this review report:

```text
$ git branch --show-current
feature/runtime-lifecycle-hardening

$ git log --oneline -5
98acada Integrate llama.cpp adapter and harden engine lifecycle
c59065f Harden runtime lifecycle with synchronization and tests
d3b48da Track CI workflow, untrack notes, add Day 1 bootstrap report
c89deeb Add dependency and license inventory template
5854c42 Update docs and build script for dual macOS architecture support

$ git status --short
 M CMakeLists.txt
 M README.md
?? examples/
?? reports/day4-design.md
?? reports/day4-final-gate-review.md
?? reports/day4-gate-fix-report.md
?? reports/day4-implementation-report.md
?? reports/day4-risks-and-limitations.md
?? tests/integration/day4_macos_local_runtime_integration_test.cpp

$ git diff --cached
(empty)
```

Assessment:
- HEAD remains `98acada`; no commit/amend/amend of history occurred.
- No staged changes.
- Working tree contains the expected pre-existing Day 4 files (`examples/macos_local_runtime/main.cpp`, Day 4 integration test, Day 4 design/implementation/risks/final-review reports) plus the new gate-fix report.
- `git diff` shows only `CMakeLists.txt` (fix + pre-existing Day 4 target additions) and `README.md` (pre-existing Day 4 example documentation); no Runtime, engine interface, llama.cpp adapter, or test source modifications appear in the diff.
- This review added only `reports/day4-fd4-01-independent-review.md`; no other file was changed by the reviewer.
- All Day 2/Day 3 committed content and reports remain intact.

## 3. Exact CMake changes inspected

`CMakeLists.txt:26-28` (new feature-conditional Threads discovery):
```cmake
if(EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP)
    find_package(Threads REQUIRED)
endif()
```
`find_package(Threads REQUIRED)` was removed from the earlier `if(EDGEMIND_BUILD_TESTS)` block (now `CMakeLists.txt:30-41`). Target declarations remain in the existing Day 4 structure:
- `edgemind_macos_local_runtime` declared at `CMakeLists.txt:86-93` inside `if(EDGEMIND_WITH_LLAMA_CPP)`, linking `Threads::Threads` at line 88.
- Day 4 integration test and existing adapter tests remain inside `if(EDGEMIND_BUILD_TESTS)` nested in `if(EDGEMIND_WITH_LLAMA_CPP)` (`CMakeLists.txt:95-136`), linking `Threads::Threads` at lines 121, 127, 133.
- Core test `runtime_lifecycle_test` links `Threads::Threads` at `CMakeLists.txt:37`.

The options `EDGEMIND_BUILD_TESTS` and `EDGEMIND_WITH_LLAMA_CPP` are defined at `CMakeLists.txt:4-5`, before the conditional at line 26. CMake evaluates the condition before any target using `Threads::Threads` is declared. No duplicate `find_package(Threads REQUIRED)` remains.

## 4. Threads dependency analysis

Every target referencing `Threads::Threads`:
1. `runtime_lifecycle_test` (`CMakeLists.txt:37`) — only exists when `EDGEMIND_BUILD_TESTS=ON`, in which case line 26 condition is true and Threads is discovered.
2. `llama_cpp_engine_unit_test` (`121`) — exists only with tests + adapter ON; discovery occurred.
3. `llama_cpp_engine_integration_test` (`127`) — same; discovery occurred.
4. `day4_macos_local_runtime_integration_test` (`133`) — same; discovery occurred.
5. `edgemind_macos_local_runtime` (`88`) — exists when `EDGEMIND_WITH_LLAMA_CPP=ON` regardless of tests; line 26 condition true; discovery occurs before line 86 target declaration.

Declaration order is correct: `find_package` runs at line 26; all target link commands occur later (`37`, `88`, `121`, `127`, `133`). No case exists where a target references `Threads::Threads` with both options OFF, because no such target is declared. Core-only tests-disabled builds evaluate the condition false and do not discover Threads.

## 5. Core-only isolation assessment

Verified by fresh configure/build:
- `EDGEMIND_WITH_LLAMA_CPP=OFF`, `EDGEMIND_BUILD_TESTS=ON` (Debug): configured/built without llama.cpp source; 2/2 tests passed.
- `EDGEMIND_WITH_LLAMA_CPP=OFF`, `EDGEMIND_BUILD_TESTS=OFF` (Release): configured/built `edgemind_core` only; no Threads discovery and no llama.cpp subdirectory/target involvement.

The fix does not add a mandatory dependency to Core-only builds. No `llama` target or adapter source is referenced when `EDGEMIND_WITH_LLAMA_CPP=OFF`. Conditional Threads discovery only activates when tests or adapter are enabled, matching actual target usage.

## 6. Test matrix with actual commands and results

Environment: macOS x86_64, CMake 3.20.3, AppleClang 17.0.0.
Pinned llama.cpp source: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/llama.cpp-src`
External model: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/models/stories260K.gguf`
Fresh review build root: `/var/folders/dx/xknd3tnn7dl67jdyk01lp5jh0000gn/T/deveco/fd4-01-review`

### A. Core-only Debug tests ON
Commands:
```bash
cmake -S . -B <review-root>/core-debug -DCMAKE_BUILD_TYPE=Debug \
  -DEDGEMIND_WITH_LLAMA_CPP=OFF -DEDGEMIND_BUILD_TESTS=ON
cmake --build <review-root>/core-debug --parallel
ctest --test-dir <review-root>/core-debug --output-on-failure
```
Result: configure/build success; **2/2 passed** (`runtime_contract_test`, `runtime_lifecycle_test`).

### B. Core-only Release tests OFF
Commands:
```bash
cmake -S . -B <review-root>/core-no-tests -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_WITH_LLAMA_CPP=OFF -DEDGEMIND_BUILD_TESTS=OFF
cmake --build <review-root>/core-no-tests --parallel
```
Result: configure/build success; `edgemind_core` built; no llama.cpp or Threads discovery observed in cache.

### C. Adapter Release tests OFF (mandatory F-D4-01 regression)
Commands:
```bash
cmake -S . -B <review-root>/adapter-no-tests -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_WITH_LLAMA_CPP=ON -DEDGEMIND_BUILD_TESTS=OFF \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <review-root>/adapter-no-tests --parallel
```
Result:
- Configure succeeded; no missing `Threads::Threads` error.
- Built `edgemind_core`, pinned llama.cpp, `edgemind_llama_cpp`, and `edgemind_macos_local_runtime`.
- Only executable in build root: `edgemind_macos_local_runtime`; no test executables; `edgemind_llama_cpp_testable.dir` absent.
- `flags.make` for `edgemind_llama_cpp` and `edgemind_macos_local_runtime`: no `EDGEMIND_LLAMA_CPP_TEST_HOOKS`.

Example run with real GGUF:
```bash
EDGEMIND_TEST_MODEL_PATH=<model> \
  <review-root>/adapter-no-tests/edgemind_macos_local_runtime
```
Observed stdout:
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
Exit status 0.

### D. Adapter Debug tests ON
Commands (existing Debug build re-configured/rebuilt by reviewer):
```bash
cmake -S . -B <debug-build> -DCMAKE_BUILD_TYPE=Debug \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <debug-build> --parallel
EDGEMIND_TEST_MODEL_PATH=<model> ctest --test-dir <debug-build> --output-on-failure
```
Result: **5/5 passed** (`runtime_contract_test`, `runtime_lifecycle_test`, `llama_cpp_engine_unit_test`, `llama_cpp_engine_integration_test`, `day4_macos_local_runtime_integration_test`).

### E. Adapter Release tests ON
Commands (existing Release build re-configured/rebuilt by reviewer):
```bash
cmake -S . -B <release-build> -DCMAKE_BUILD_TYPE=Release \
  -DEDGEMIND_BUILD_TESTS=ON -DEDGEMIND_WITH_LLAMA_CPP=ON \
  -DEDGEMIND_LLAMA_CPP_SOURCE_DIR=<pinned-llama-cpp-source>
cmake --build <release-build> --parallel
EDGEMIND_TEST_MODEL_PATH=<model> ctest --test-dir <release-build> --output-on-failure
```
Result: **5/5 passed**.

### Not run / not available in this gate-fix review
- Adapter ASan+UBSan / TSan: NOT RUN.
- GitHub Actions / Linux / ARM64: NOT RUN.
- LeakSanitizer `detect_leaks=1`: NOT AVAILABLE on local macOS.

## 7. Production/test-hook isolation assessment

- CMake still defines `EDGEMIND_LLAMA_CPP_TEST_HOOKS=1` only on `edgemind_llama_cpp_testable` (`CMakeLists.txt:96-109`), inside `if(EDGEMIND_BUILD_TESTS)`.
- Adapter tests-off build (`Test C`) did not create `edgemind_llama_cpp_testable.dir` or test executables.
- `flags.make` inspection of `edgemind_llama_cpp` and `edgemind_macos_local_runtime` in the tests-off build showed no `EDGEMIND_LLAMA_CPP_TEST_HOOKS`.
- No change to production/test target isolation was introduced by the F-D4-01 fix.

## 8. Scope and unintended-change assessment

- CMake fix is limited to moving/condensing `find_package(Threads REQUIRED)` into the feature-conditional block; no target definitions removed/duplicated; existing Day 3 test targets preserved.
- No Runtime, IInferenceEngine, llama.cpp adapter, public API, example, or test source changes were made by the fix (the untracked Day 4 example/test files are pre-existing Day 4 implementation pending review).
- README contains pre-existing Day 4 example documentation; no gate-fix change there.
- Reports updated are `reports/day4-implementation-report.md`, `reports/day4-risks-and-limitations.md`, and new `reports/day4-gate-fix-report.md`; prior reports were not overwritten/deleted.
- No unexpected file deletions or staged changes observed.

## 9. Report consistency assessment

Mostly consistent:
- `reports/day4-implementation-report.md` section 11 accurately records the F-D4-01 fix and Tests A–E, distinguishing them from earlier Day 4 validation.
- `reports/day4-gate-fix-report.md` records original defect, root cause, exact CMake change, executed results, example evidence, remaining risks, and FIXED status; it explicitly notes sanitizers were not rerun in the gate fix and that the Day 4 review recorded an ASan-only pass.
- `reports/day4-risks-and-limitations.md` adds F-D4-01 closure while preserving all other risks.

Minor inconsistency identified (Low, non-blocking):
- `reports/day4-risks-and-limitations.md:22-25` (M-D4-02) still states Adapter ASan-only was not executed for Day 4 and Day 4 example/integration "has not been proven under sanitizers", while `reports/day4-final-gate-review.md` (test matrix / F-D4-03) and `reports/day4-gate-fix-report.md:154` record an independent reviewer Day 4 ASan-only run (5/5 + example pass). ASan+UBSan/TSan remain NOT RUN. This should be reworded later to distinguish reviewer ASan-only evidence from unrerun ASan+UBSan/TSan; it does not affect F-D4-01.

No other report inconsistency was identified within scope.

## 10. Remaining risks and unverified items

Preserved and still valid:
- GitHub Actions CI not validated for `98acada` or uncommitted Day 4 changes.
- Linux and ARM64 validation not performed.
- Adapter ASan+UBSan and TSan not rerun for Day 4/gate fix; historical third-party llama.cpp `ggml-cpu/ops.cpp` findings remain upstream/out of EdgeMind scope (do not attribute to EdgeMind without evidence).
- Local macOS LeakSanitizer unavailable.
- Process-global llama.cpp backend lifecycle (`std::call_once`, no `llama_backend_free`) and stderr logging.
- CPU-only inference, 2048-token context cap, no chat template rendering.
- Unique request ID requirement for unambiguous cancellation.
- Test model provenance/licensing restrictions; model not committed.
- Day 4 changes remain uncommitted pending human review.
- F-D4-01 is closed/fixed; none of the above risks were removed or downgraded.

## 11. Findings

### F-FIX-01 — Low — Documentation consistency in Day 4 risk register
- **File/line**: `reports/day4-risks-and-limitations.md:22-25` (M-D4-02), compared with `reports/day4-final-gate-review.md` (test matrix/F-D4-03) and `reports/day4-gate-fix-report.md:154`.
- **Evidence**: M-D4-02 says Adapter ASan-only was not executed for Day 4 and Day 4 example/integration has not been proven under sanitizers; the Day 4 final review records reviewer execution of Adapter ASan-only (5/5) and example pass, and gate-fix report acknowledges that reviewer run while stating ASan+UBSan/TSan were not rerun.
- **Impact**: Risk wording is stale/ambiguous about ASan-only coverage; could confuse future reviewers. Does not affect the F-D4-01 CMake fix or production code.
- **Required action**: Update M-D4-02 wording in a separate documentation change to say reviewer Level Day 4 ASan-only (`detect_leaks=0`) passed (5/5 + example), while Adapter ASan+UBSan/TSan and LSan remain unverified. No code change needed.

No new functional, CMake, build-system, or isolation findings were identified within the review scope. F-D4-01 is confirmed fixed.

## 12. Final verdict

**PASS_WITH_WARNINGS**

- F-D4-01 is confirmed **FIXED**: the conditional Threads discovery covers every target using `Threads::Threads`, the mandatory `EDGEMIND_WITH_LLAMA_CPP=ON` + `EDGEMIND_BUILD_TESTS=OFF` configure/build succeeds, the real-GGUF example runs successfully, Core-only isolation is preserved, production/test-hook isolation is preserved, and Tests A–E passed under independent re-execution.
- PASS rather than PASS_WITH_WARNINGS is not chosen only because pre-existing non-blocking validation gaps remain (CI/Linux/ARM64, Adapter ASan+UBSan/TSan, local LSan) and the minor Low report-consistency issue F-FIX-01 remains.
- This PASS_WITH_WARNINGS verdict covers the F-D4-01 gate fix only; it does not automatically approve the full Day 4 implementation or authorize Day 5.

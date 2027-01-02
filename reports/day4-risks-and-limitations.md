# Day 4 — Risks and Limitations Register

Date: 2026-01-01
Branch: `feature/runtime-lifecycle-hardening`
Day 4 state: implemented and locally verified on macOS x86_64; Day 4 changes uncommitted (no commit/push/merge)

No Critical or High defects confirmed in EdgeMind-owned Day 4 code.

## Critical
None confirmed.

## High
None confirmed in EdgeMind-owned code.

## Medium

### M-D4-01. CI and non-x86_64 validation unavailable
- **Evidence**: Local host is macOS x86_64. GitHub Actions, Linux, and ARM64 runs were not executed for the Day 2 + Day 3 committed baseline (`98acada`) or uncommitted Day 4 changes.
- **Impact**: Cross-platform build/runtime behavior and CI sanitizer/adapter jobs are unverified.
- **Next action**: After human approval, commit/push Day 4 changes on a feature branch and execute CI, including Linux adapter and macOS arm64 jobs.

### M-D4-02. Adapter ASan+UBSan and TSan not rerun for Day 4
- **Evidence**: Day 4 required local Core Debug/Release and Adapter Debug/Release real-GGUF gates passed. The independent Day 4 final-gate review executed Adapter ASan-only Debug with real GGUF (`ASAN_OPTIONS=detect_leaks=0:halt_on_error=1`) and the example under ASan-only; both passed (CTest 5/5 and example all steps). Leak detection was not enabled because LSan is unavailable locally (`detect_leaks=0`). Adapter ASan+UBSan and TSan were NOT run for Day 4 or the F-D4-01 gate fix. Historical Day 3 adapter ASan+UBSan/TSan full-integration findings remain third-party llama.cpp/ggml issues (`ops.cpp`), not EdgeMind adapter code.
- **Impact**: Adapter ASan-only (non-leak-checked) has reviewer execution evidence; full-adapter ASan+UBSan, TSan, and leak-checked ASan integration remain unverified.
- **Next action**: Decide whether to isolate sanitizer instrumentation to EdgeMind targets or track upstream findings before rerunning ASan+UBSan/TSan; keep ASan+UBSan/TSan documented as NOT RUN until executed. Do not claim ASan+UBSan/TSan passed.

### M-D4-03. Process-global llama backend lifecycle and stderr logging
- **Evidence**: `engines/llama_cpp/src/llama_cpp_engine.cpp` initializes llama backend once via `std::call_once`; `llama_backend_free` is not called; llama.cpp logger writes diagnostics to stderr (observed during invalid-GGUF example run).
- **Impact**: Backend state persists for process lifetime; application stderr may contain upstream diagnostic output.
- **Next action**: Document for library consumers; add a logger configuration hook only if product requirements demand quiet logging.

## Low

### L-D4-01. LeakSanitizer unavailable locally
- **Evidence**: Local macOS ASan does not support `detect_leaks=1`; Day 4 runs did not include LSan. Resource cleanup was validated through `is_loaded()` checks, unload/reload/shutdown/destroy paths, and existing RAII code inspection.
- **Next action**: Validate Linux CI ASan with `detect_leaks=1`; do not claim local leak-detection proof.

### L-D4-02. Request ID uniqueness requirement
- **Evidence**: Example and Day 4 integration use unique IDs for each generation; `cancel(request_id)` matches only active ID, so reusing the same request ID could make a delayed cancel ambiguous.
- **Next action**: Application callers must use unique request IDs; keep documented in ADR-0008 / risks register (Day 3 L7).

### L-D4-03. CPU-only, 2048-token context cap, no chat template
- **Evidence**: Existing adapter configuration and request validation remain unchanged: CPU-only, context capped at 2048 tokens, prompts are message contents joined by newline, prompt+max_tokens exceeding context returns `InvalidArgument` (no silent truncation).
- **Impact**: Not suitable yet for larger models/contexts or production chat-template fidelity.
- **Next action**: Future ADR/iteration for context sizing, templates, and backend acceleration.

### L-D4-04. Test model provenance/licensing
- **Evidence**: Integration/example validation uses external `stories260K.gguf` (ggml-org CI test model; TinyStories MIT model card) loaded from a temp path; no model weights are committed and no download code exists.
- **Next action**: Verify redistribution requirements before any future repository packaging; keep model external.

### L-D4-05. Day 4 changes uncommitted
- **Evidence**: Day 2 + Day 3 were committed as `98acada`; Day 4 files remain uncommitted by instruction.
- **Next action**: Human review then commit/push after approval; do not merge without CI review.

### L-D4-06. Example/integration cancellation depends on observable first token
- **Evidence**: Deterministic cancellation uses a first-token callback signal with bounded 10-second `wait_for` safety; if a model emits EOG before any callback, cancellation could be inconclusive. Current stories260K validation reliably emits tokens.
- **Impact**: Test/example timeout fails clearly rather than hanging; alternate models with immediate EOG may not exercise the cancellation path without prompt adjustment.
- **Next action**: Keep bounded waits; if supporting arbitrary models later, adapt cancellation coordination independently of first token.

## F-D4-01 Gate Fix Closure (2026-01-01)

### F-D4-01 — Missing `Threads::Threads` when tests disabled — CLOSED / FIXED
- **Original issue**: `find_package(Threads REQUIRED)` only ran when `EDGEMIND_BUILD_TESTS=ON`, while `edgemind_macos_local_runtime` linked `Threads::Threads`; adapter builds with tests disabled failed to configure.
- **Fix**: `CMakeLists.txt` now discovers Threads when `EDGEMIND_BUILD_TESTS OR EDGEMIND_WITH_LLAMA_CPP`, and the duplicate tests-scope discovery was removed.
- **Verification**: Core Debug tests ON 2/2; Core Release tests OFF build success; Adapter Release tests OFF configure/build success with example real-GGUF run passed and no test hooks/targets; Adapter Debug/Release tests ON 5/5 each (macOS x86_64, CMake 3.20.3).
- **Residual risk**: none specific to F-D4-01. All other risks above remain open and unchanged (CI/Linux/ARM64, adapter ASan+UBSan/TSan, local LSan, process-global backend/logging, CPU-only/2048 cap/no chat template, unique request IDs, model licensing, cancellation first-token dependency).

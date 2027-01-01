# Day 3 Risks and Limitations Register

Date: 2026-12-31 (updated 2026-01-01 for Day 3 gate fixes)
Branch: `feature/runtime-lifecycle-hardening` (uncommitted Day 2 + Day 3 working tree)

No Critical or High confirmed defects found in EdgeMind code. Third-party sanitizer findings and unverified CI/platforms are listed below.

## Critical
None confirmed.

## High
None confirmed in EdgeMind code.

## Medium

### M1. Third-party llama.cpp/ggml sanitizer findings during real inference
- **Evidence**: ASan+UBSan integration abort at `llama.cpp/ggml/src/ggml-cpu/ops.cpp:9116`; TSan data race at `ops.cpp:4292` (`ggml_compute_forward_rms_norm_f32`). ASan-only integration passed 4/4 (re-verified for gate fix).
- **Severity**: Medium (third-party upstream; not EdgeMind adapter code)
- **Reproduction**: Build with global sanitizer flags and run real-model integration.
- **Verification**: Observed locally on macOS x86_64; upstream not investigated/fixed. Adapter ASan+UBSan/TSan integration not rerun in gate fix; prior results unchanged.
- **Next action**: Isolate sanitizer instrumentation to EdgeMind targets or report upstream; do not treat as Core defect.

### M2. CI and non-x86_64 validation unavailable for Day 2 + Day 3 changes
- **Evidence**: Changes uncommitted/unpushed; local host macOS x86_64. Day 2 `asan-ubsan`, `tsan` jobs and new `llama-cpp-adapter` job unexecuted on GitHub.
- **Severity**: Medium
- **Next action**: After approval, commit/push on feature branch and verify CI (especially Linux adapter build and macOS arm64 CI).

### M3. Load failure injection seam exists in a test-only build target
- **Evidence**: Gate fix added private `engines/llama_cpp/src/llama_cpp_engine_test_hooks.h`, compiled only into `edgemind_llama_cpp_testable` when `EDGEMIND_BUILD_TESTS`; the production `edgemind_llama_cpp` target and public header contain no hooks.
- **Status**: Unit tests now deterministically cover exceptions before model acquire, after model acquire, after context create, and before commit, plus cleanup order and retry safety.
- **Residual risk**: Synthetic resources are only used in the test-only target; real llama.cpp allocation failures are still covered by invalid-GGUF tests, code inspection, and real model load/unload/reload/ASan-only runs.
- **Next action**: Keep hooks out of installed/public headers and production builds; revisit only if broader fault injection is required.

### M4. Process-global llama backend lifecycle
- **Evidence**: `llama_backend_init` via `std::call_once`; `llama_backend_free` not called; global logger not overridden.
- **Severity**: Medium/Low (documented)
- **Risk**: Backend stays initialized for process lifetime; llama logs noisy on stderr.
- **Next action**: Document for library consumers; override logger if quiet logging needed.

## Low

### L1. CPU-only, context capped at 2048 tokens
- No Metal/CUDA/Vulkan; models/requests larger than cap rejected. Documented in ADR-0008/README.

### L2. No chat template rendering
- Message contents joined with newline; application/HTTP layer must format prompts/templates. Documented.

### L3. Prompt+max_tokens validation strict
- Request rejected if sum exceeds context window instead of truncating; documented.

### L4. LeakSanitizer unavailable locally
- macOS ASan `detect_leaks=1` unsupported; no local heap-leak proof for llama resources; Linux CI leak job unverified.

### L5. Working tree contains uncommitted Day 2 + Day 3 changes
- Preserved per instruction; evidence patch is working-tree diff vs `c59065f`.

### L6. Integration test model provenance/licensing note
- `stories260K.gguf` is from ggml-org CI test models repo whose README states test use only; TinyStories upstream model card states MIT. Not committed; verify license requirements before any redistribution.

### L7. Same request ID reuse across generations
- Late-cancel regression uses distinct request IDs (`req-old` vs `req-new`). `cancel(request_id)` cannot distinguish two different generations that reuse the same request ID; callers should use unique request IDs per generation.

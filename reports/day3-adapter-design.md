# Day 3 — llama.cpp Engine Adapter Design

Date: 2026-12-31
Branch: `feature/runtime-lifecycle-hardening` (uncommitted Day 2 + Day 3 working tree)
Core public API: unchanged.

## 1. Proposed source tree

```text
engines/llama_cpp/
  include/edgemind/llama_cpp_engine.h   # adapter public header (no llama.h includes; PIMPL)
  src/llama_cpp_engine.cpp              # all llama.cpp integration isolated here
tests/unit/llama_cpp_engine_unit_test.cpp
tests/integration/llama_cpp_engine_integration_test.cpp
```

Only the adapter `.cpp` includes `<llama.h>`; no llama.cpp header/type is exposed to Core or to adapter consumers.

## 2. CMake integration
- New option `EDGEMIND_WITH_LLAMA_CPP` (default `OFF`); Core and existing tests build unchanged when OFF.
- When ON: fetch pinned llama.cpp with `FetchContent` (tag `v1.3.0`, commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a`), disable tools/examples/tests/server/common/UI and GPU/SDK backends (CPU-only: `GGML_METAL=OFF`, `GGML_CUDA=OFF`, etc.), build static libs, add `edgemind_llama_cpp` static library and adapter tests.
- Optional `EDGEMIND_LLAMA_CPP_SOURCE_DIR` cache variable to use a local pinned checkout for offline/reproducible local builds; default fetch requires network on first configure.
- Adapter links `edgemind_core` publicly and `llama` privately.

## 3. llama.cpp dependency version and pinning
- Upstream: https://github.com/ggml-org/llama.cpp
- Release tag: `v1.3.0`, commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a` (MIT license).
- FetchContent pins the release tag; the exact commit hash is documented in README/THIRD_PARTY_NOTICES/ADR-0008. Moving branches are never used.

## 4. Model resource ownership
- Engine owns `llama_model*` through `std::unique_ptr` with llama deleter (`llama_model_free`).
- Loaded model ID stored in Engine for mismatch validation (in addition to Runtime check).
- `load_model` is transactional per ADR-0007: model, context, and sampler probe must all initialize; any failure frees all partially acquired resources via RAII before returning error.

## 5. Context resource ownership
- Engine owns a persistent `llama_context*` created at `load_model` after model load (RAII, `llama_free`).
- Context size: `min(model_n_ctx_train, 2048)` (bounded KV memory; documented limitation). Before each generation the KV memory is cleared with `llama_memory_clear` so requests are independent.
- If context creation fails during load, partially acquired model is freed and load returns `ModelLoadFailed`.

## 6. Sampler resource ownership
- Per-generation sampler chain created on the stack/RAII (`llama_sampler_free`), parameterized by `GenerationOptions` (greedy when temperature <= 0; otherwise top_k/top_p/temp/dist chain).
- Load performs a probe sampler-chain creation (greedy) and frees it; failure fails load transactionally.
- Per-generation batch (`llama_batch_ext*`) owned by RAII (`llama_batch_ext_free`); any sampler/batch failure cleans up local resources via RAII.

## 7. Initialization and shutdown
- Process-global `llama_backend_init()` called once via `std::call_once` on first engine load (documented; `llama_backend_free` not called because backend state is process-global and `llama.cpp` notes it is mainly for MPI).
- Load: validate path/existence/readability → create model → context → sampler probe → store resources and loaded ID.
- Unload: clear active request/lifecycle state, reset context then model (destruction order: batch/sampler local per generation; engine members declared model before context so context frees first). `llama.cpp` free APIs are void, so unload failure is not reportable; repeated unload returns `NotFound`. Engine destructor frees remaining owned resources.
- Runtime still owns the Engine via `std::unique_ptr` and enforces lifecycle/shutdown ordering.

## 8. Error mapping
- Empty/missing/non-regular/unreadable path → `InvalidArgument` (or `ModelLoadFailed` for model parse failure).
- Invalid GGUF/model load/context/sampler failure → `ModelLoadFailed`.
- Generate without loaded model or model ID mismatch → `NotFound`.
- Invalid request fields/options/context overflow → `InvalidArgument`.
- Tokenization/process/sampler/token-to-piece errors → `InferenceFailed` / `Internal`.
- Cancellation → `Cancelled`; C++ exceptions caught inside adapter and mapped to `Internal` with RAII cleanup.

## 9. Cancellation implementation
- `std::atomic<bool> cancel_requested_` plus active request ID guarded by a small mutex (not held during generation/callbacks).
- `cancel(request_id)` sets flag only when ID matches active request; never throws and does not touch llama context.
- Generation checks the flag before/between decode and token steps; context abort callback also reads the atomic so CPU decode can abort early. Flag reset at each generation start.
- Serialization: an engine operation mutex serializes load/unload/generate (Runtime already enforces single generation); cancel never takes the operation mutex so cross-thread cancel and callback-initiated cancel cannot deadlock.

## 10. Callback lifetime
- `TokenCallback` is invoked synchronously inside `generate()` only, never retained, never called after return.
- Exceptions thrown by callback are caught, terminate generation, and return `Internal`.
- No engine state mutex is held across callback invocation (only operation serialization mutex; callback reentry through Runtime `cancel`/`shutdown` uses the small cancel-state mutex only).

## 11. Thread-safety strategy
- Load/unload/generate are serialized by one engine operation mutex.
- `cancel()` is lock-free wrt operation mutex, uses atomic flag and brief state mutex for active request ID.
- `is_loaded()` uses atomic bool.
- llama.cpp context/model mutation happens only while operation mutex is held; no concurrent llama calls.

## 12. Failure recovery
- Failed load cleans all partial resources and leaves Engine unloaded (ADR-0007).
- Failed unload (not reportable by llama free APIs) cannot occur; context/model freed and tracking cleared only on success.
- Cancellation resets flag at next generation start; subsequent generation is supported and tested.
- Repeated unload returns `NotFound`; engine destruction always releases remaining resources.

## 13. Unit and integration test strategy
- Unit tests (no model): engine construct/destruct, generate before load, unload before/repeated, invalid/empty path, invalid GGUF file, load failure, cancel unknown/no-active, callback not invoked on failure, error mapping.
- Integration tests: require `EDGEMIND_TEST_MODEL_PATH`; if unset/missing print `SKIPPED` and return code 77 (`SKIP_RETURN_CODE 77` in CTest — reported as Skipped, not Passed). With model: load, generate short output, deterministic cancellation during active generation via callback/thread synchronization, generate again, unload, reload, generate again, destroy.
- Test model for local validation: `ggml-org/models` `tinyllamas/stories260K.gguf` (1.1 MB, SHA-256 `270cba1bd5109f42d03350f60406024560464db173c0e387d91f0426d3bd256d`); upstream TinyStories model card license MIT; hosted for llama.cpp CI; not committed to repo.
- Context/sampler creation failure injection: not exposed via production hooks to avoid unnecessary abstraction; covered by transactional code inspection and invalid-model load failure tests. Marked as untested injection path.

## 14. macOS architecture support
- CPU-only llama.cpp build (Metal/CUDA/etc. disabled) for both arm64 and x86_64; same CMake options per architecture.
- Local validation on macOS x86_64; arm64/Linux CI validation pending workflow update/push.

## 15. Known limitations
- CPU-only, single active generation, no request queue, no async engine API.
- No chat template/Jinja rendering: message contents joined with newlines for prompt bootstrap.
- Context capped at 2048 tokens; prompt + max_tokens exceeding context returns `InvalidArgument`.
- Process-global llama backend initialization; `llama_backend_free` not called.
- llama.cpp logs remain on stderr (global logger not overridden).
- Adapter unit tests cannot inject context/sampler allocation failures.
- Integration test needs external model file; skipped otherwise.
- Not production-ready; no Android/HarmonyOS validation.

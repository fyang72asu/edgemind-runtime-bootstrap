# Day 4 — macOS Local-first Inference Runtime Integration Design

Date: 2026-01-01
Branch: `feature/runtime-lifecycle-hardening`
Scope: minimal macOS local inference workflow using Core Runtime + `IInferenceEngine` + `LlamaCppEngine` + real GGUF model.

## 1. Application-to-Runtime call flow

The Day 4 example executable (`examples/macos_local_runtime/main.cpp`) constructs:
1. a `LlamaCppEngine` instance;
2. a `Runtime` owning that engine through `std::unique_ptr<IInferenceEngine>`;
3. then drives only the existing `Runtime` public API:
   `load_model` -> `state` -> `generate` -> callbacks -> `cancel` -> `generate` -> `unload_model` -> `load_model` -> `generate` -> `shutdown` -> `state`.

The application never bypasses `Runtime` for load/generate/cancel/unload/shutdown. A raw `LlamaCppEngine*` handle is retained only to query `is_loaded()` after shutdown as a resource-release verification, not to invoke lifecycle or inference operations.

## 2. Runtime-to-Engine call flow

`Runtime` calls `IInferenceEngine` methods outside its internal mutex:
- `Runtime::load_model` -> `IInferenceEngine::load_model`
- `Runtime::generate` -> `IInferenceEngine::generate`
- `Runtime::cancel` -> `IInferenceEngine::cancel`
- `Runtime::unload_model` -> `IInferenceEngine::unload_model`
- `Runtime::shutdown` -> cancel active request if any, wait for active work, at most one final `unload_model`, then `Stopped`.

`LlamaCppEngine` is the only implementation linked by the example and real-model integration tests.

## 3. Model lifecycle

- Model selection comes from an explicit model path: `--model <path>` argument or `EDGEMIND_TEST_MODEL_PATH` environment variable.
- No model weights are committed; no hardcoded user-home path is used; no download behavior is added.
- Missing path, unreadable file, empty descriptor fields, or invalid GGUF fail in `Runtime`/`LlamaCppEngine` with clear status messages and non-zero example exit where applicable.
- Model ID is chosen by the application and must match `GenerationRequest::model_id`.
- Unload releases llama context then model; reload creates a fresh model/context pair.
- Existing CPU-only, 2048-token context cap, and strict prompt+max_tokens validation remain unchanged; no silent truncation.

## 4. Generation lifecycle

- Requests use unique `request_id` values for each generation.
- `GenerationRequest` carries model ID, messages, and `GenerationOptions`; synchronous `generate` returns `Status`.
- On success, cancellation, or engine/callback failure, `Runtime` restores `ModelLoaded` (or finishes shutdown teardown if shutdown was requested).
- Real adapter generation clears KV memory per request and runs on the calling thread.

## 5. Token callback lifecycle

- `TokenCallback` is synchronous, invoked by `LlamaCppEngine::generate` on the generating thread while `Runtime` is `Busy`.
- The callback is not retained and is never invoked after `generate` returns.
- Engine operation mutex is released before callbacks execute; callbacks may call `Runtime::state`, `cancel`, `unload_model` (returns `Busy`) and `shutdown` under existing ADR-0006 semantics.
- Callback exceptions are caught inside the adapter and mapped to `ErrorCode::Internal`; the engine cleans request state and `Runtime` returns to `ModelLoaded` so subsequent requests can proceed.
- No asynchronous callback API is introduced.

## 6. Cancellation flow

- Example and integration test run cancellation from a separate thread while generation is active.
- Deterministic coordination uses mutex + condition variable: first token callback signals the canceller thread and waits for cancellation issue; canceller calls `Runtime::cancel(request_id)`; generation observes the adapter's atomic cancel flag and returns `Cancelled`.
- Cancelling an old request ID after a new request starts must not cancel the new request (ADR-0008 / B-01 behavior).
- Cancellation is best-effort and reported only when the engine returns `Cancelled`; after cancellation another generation with a new request ID is supported.

## 7. Shutdown behavior

- `Runtime::shutdown` cancels active generation, waits for generation/lifecycle operations to drain, makes at most one final unload when a model is tracked as loaded, clears tracking, and reaches `Stopped`.
- Example calls `shutdown()` explicitly, verifies `RuntimeState::Stopped`, verifies `LlamaCppEngine::is_loaded() == false` while the engine is still owned by `Runtime`, then destroys `Runtime`.
- Repeated `shutdown()` calls are safe and idempotent; covered by Core lifecycle tests and Day 4 integration test.
- Runtime destructor runs `shutdown()` before releasing the engine; engine destructor releases any remaining llama model/context resources.

## 8. Error propagation

- `Status` carries `ErrorCode` and message from adapter through `Runtime` to the application.
- Engine exceptions are caught by Runtime and mapped to `ErrorCode::Internal`.
- Load failure/exception leaves Runtime `Error` with no loaded-model tracking; retry from `Error` is allowed (ADR-0007/0006).
- Generation/callback failure returns from `generate` and leaves model loaded for retry/unload.
- Unload failure retains tracking and `Error` for retry; shutdown performs one final cleanup attempt.
- The example prints clear diagnostics to stderr on failure and returns non-zero exit code; missing model path fails before attempting load.

## 9. Thread ownership

- The main thread owns `Runtime`, lifecycle calls, and synchronous `generate` calls.
- `Runtime::generate` invokes callbacks on the main/generating thread.
- A dedicated `std::thread` performs cross-thread `Runtime::cancel` while the main thread is generating; the two coordinate only through a test/example mutex and condition variable, not engine internals.
- The cancellation thread is joined before subsequent lifecycle calls or shutdown.
- Callers do not destroy `Runtime` while another thread is inside a Runtime method; shutdown waits for active generation/lifecycle operations before returning.

## 10. Resource ownership

- Application owns the `Runtime` and transfers engine ownership into it at construction (`std::unique_ptr<IInferenceEngine>`).
- `Runtime` owns the engine for its lifetime and destroys it after shutdown drains active work.
- `LlamaCppEngine` owns persistent `llama_model` and `llama_context` through RAII deleters; declaration order and unload order free context before model.
- Sampler and batch resources are per-generation RAII objects; load probe sampler is RAII and released on success/failure.
- No model file is modified or copied; the integration test model remains external (configured path only).

## Public API changes

None planned. Existing `Runtime`, `IInferenceEngine`, `LlamaCppEngine`, and value/status types are sufficient for the Day 4 workflow. No new public methods, fields, or enums are required; no llama.cpp types are exposed in public headers.

Alternatives considered:
- **Bypass Runtime for direct engine calls**: rejected; would not demonstrate Runtime lifecycle/cancellation/shutdown integration.
- **Add async generation API**: rejected; current contract is synchronous with cross-thread cancel and no Day 4 scope need.
- **Add model download CLI**: rejected; out of scope and conflicts with local-first/no unreviewed network behavior.
- **Add HTTP/OpenAI server**: explicitly out of Day 4 scope.

## Implementation plan

1. Add `examples/macos_local_runtime/main.cpp` and CMake executable target built when `EDGEMIND_WITH_LLAMA_CPP=ON`.
2. Add Day 4 integration test target exercising full Runtime-to-LlamaCppEngine workflow plus missing-path/invalid-GGUF load failure recovery, callback exception recovery, cancellation, reload, repeated shutdown, and resource cleanup.
3. Preserve all existing B-01/B-02 semantics and Day 2/Day 3 tests.
4. Update README with build/run instructions for the example.
5. Write Day 4 implementation and risks reports after actual local execution.

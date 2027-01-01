# ADR-0008: llama.cpp engine adapter boundary, pinning and resource ownership

- Status: Accepted
- Date: 2026-12-31

## Context
EdgeMind needs a real inference backend behind `IInferenceEngine` without leaking llama.cpp types into Core or Runtime. Day 3 integrates llama.cpp as an optional, CPU-only adapter. The adapter must obey Runtime lifecycle and ADR-0007 engine resource contracts.

## Decision

### Boundary
- Adapter lives under `engines/llama_cpp`; only `engines/llama_cpp/src/llama_cpp_engine.cpp` includes `<llama.h>`.
- Public adapter header exposes `LlamaCppEngine` via PIMPL; no llama.cpp types appear in Core, Runtime or adapter public headers.
- Core builds unchanged with `EDGEMIND_WITH_LLAMA_CPP=OFF` (default). Adapter builds/tests only when ON.

### Dependency pinning
- Upstream: `ggml-org/llama.cpp`, release tag `v1.3.0`, commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a` (MIT).
- FetchContent pins `GIT_TAG v1.3.0` (release tag, not a moving branch); `EDGEMIND_LLAMA_CPP_SOURCE_DIR` allows a local checkout of the same pin. First configure requires network unless local source is provided.
- CPU-only configuration: shared libs off, tools/examples/tests/server/common/UI off, Metal/CUDA/Vulkan/SYCL/RPC off. GPU acceleration is not required or promised.

### Resource ownership
- Engine owns persistent `llama_model` and `llama_context` (`std::unique_ptr` with llama deleters); declaration order guarantees context is freed before model.
- Load is transactional: model, context and a greedy sampler probe must all initialize; RAII frees all partial resources on failure/exception.
- Sampling chain and extended batch are per-generation RAII objects, freed when `generate` returns.
- Destructor releases any remaining model/context; `unload_model` frees context then model and clears tracking.
- Context size is capped at 2048 tokens (`min(model_n_ctx_train, 2048)`, optionally reduced by descriptor `context_length`); KV memory is cleared before each generation.

### Concurrency, cancellation, callbacks
- Operation mutex serializes load/unload and guards the `generating` flag; during generation the mutex is released, so callbacks do not run under an engine mutex. Direct reentrant load/unload/generate while generating returns `Busy`.
- `cancel(request_id)` is thread-safe (separate cancel mutex + atomic flag), matches only the active request ID, and never throws. The llama context abort callback reads the atomic flag; generation also checks between decode/token steps. Flag is reset at each generation start.
- `TokenCallback` is invoked synchronously inside `generate`, never retained, never called after return; callback exceptions stop generation and map to `Internal`. Engine does not call callbacks from other threads.

### Process-global state
- `llama_backend_init()` is called once per process via `std::call_once`. `llama_backend_free()` is not called because the backend is process-global and multiple engines may exist.

### Error mapping
- Empty/missing/unreadable path or empty model ID → `InvalidArgument`.
- Invalid GGUF/model/context/sampler failure → `ModelLoadFailed`; partial resources freed.
- Generate without load or mismatched model ID → `NotFound`.
- Invalid request/options or prompt+max_tokens exceeding context → `InvalidArgument`.
- Decode/token/sampler failures → `InferenceFailed`/`Internal`; cancellation → `Cancelled`; callback exception → `Internal`.
- Exceptions are caught and mapped to `Internal`.

## Consequences
- Adapter unit tests run without a model; integration tests require `EDGEMIND_TEST_MODEL_PATH` and report CTest `Skipped` (exit 77) when unavailable.
- No chat template/Jinja rendering; message contents are joined with newlines.
- llama.cpp logging remains on stderr (global logger not overridden).
- CPU-only, single active generation, no request queue/async engine API; Android/HarmonyOS not validated.
- Context/sampler allocation failure injection is not exposed as a test seam; transactional cleanup is covered by code inspection and invalid-model tests.

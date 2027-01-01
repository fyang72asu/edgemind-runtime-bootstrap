# Architecture — EdgeMind Runtime

## 1. Layering

```text
Applications
  macOS CLI / future desktop UI
  Android Kotlin UI
  HarmonyOS ArkTS UI
  External API clients
        |
Platform adapters / service API
  JNI | Harmony NAPI | native CLI | HTTP server
        |
EdgeMind Core (C++17)
  Runtime lifecycle
  Model registry / manager
  Engine factory
  Request / response types
  Capability reporting
  Resource and error model
        |
Inference engine adapter (engines/llama_cpp, optional)
  llama.cpp (first implementation; CPU-only)
        |
Hardware backends
  CPU first; Metal / Vulkan only after validation
```

## 2. Dependency direction

- `core` must not include Android, HarmonyOS, Swift, Objective-C UI, HTTP framework or llama.cpp headers.
- `engines/llama_cpp` depends on `core` interfaces and llama.cpp.
- `platforms/android` and `platforms/harmonyos` depend on `core` public API.
- `services` depends on `core`, never the reverse.
- Agent harness depends on provider/service interfaces, not on engine-specific code.

## 3. Runtime object model

`Runtime` owns:
- an `IInferenceEngine`;
- a model registry/manager;
- runtime state;
- cancellation tokens for active requests.

Initial policy: at most one loaded model and one active generation per runtime instance.
Concurrency policy may be revised only with benchmark evidence and an ADR.

Lifecycle and thread-safety rules are defined in ADR-0006: state transitions and loaded-model validation are synchronized under one lock; engine calls and token callbacks run outside that lock; concurrent generation receives `Busy`; unload during generation is rejected; shutdown cancels and waits for active work, makes at most one final unload attempt, and is safe to repeat. Engine ownership remains with `Runtime` and is released only after active work completes.

Engine resource failure contracts are defined in ADR-0007: failed/throwing load is transactional and leaves the engine unloaded; failed/throwing unload preserves the loaded model and is retry-safe; Runtime retains loaded-model tracking on unload failure and allows unload retry from `Error`; engine destructor releases remaining resources.

llama.cpp integration is isolated in `engines/llama_cpp` (ADR-0008, optional `EDGEMIND_WITH_LLAMA_CPP`): only the adapter `.cpp` includes llama headers; `LlamaCppEngine` is PIMPL-based and implements `IInferenceEngine`. Engine owns persistent `llama_model`/`llama_context` with context freed before model; sampler chain and batch are per-generation RAII; CPU-only build; cancellation uses an atomic flag/active request ID and context abort callback; token callbacks run synchronously without engine locks held. Core does not depend on llama.cpp headers or libraries.

## 4. Error model

Errors are typed:
- InvalidArgument
- NotFound
- Unsupported
- Busy
- ModelLoadFailed
- InferenceFailed
- Cancelled
- Internal

Platform bridges translate typed errors into platform-appropriate exceptions/results.

## 5. Async and threading

- Never run inference on Android UI thread or HarmonyOS UI thread.
- Native callbacks must be marshalled to the platform event loop.
- Each request has an ID and cancellation handle.
- Runtime destruction cancels and waits for active work before releasing engine state.
- Callbacks execute while Runtime state is `Busy`; a `shutdown()` issued from a token callback is deferred until `generate` returns, avoiding self-deadlock.
- Do not call ArkTS/JS callbacks from arbitrary worker threads without the documented NAPI thread-safe mechanism.

## 6. Model storage

- Model weights are user-provided or downloaded through a future explicit model manager.
- Store model files in app-appropriate private or user-selected storage.
- Validate path, file readability, format and optional checksum.
- Never trust a filename extension as proof of model format.
- Do not place model weights in Git.

## 7. API service

The local HTTP service is a separate process/target from mobile embedded runtime.
Default bind: 127.0.0.1.
Remote bind requires explicit configuration and authentication.
SSE disconnect should cancel generation when configured by the service policy.

## 8. Provider routing

Provider selection is explicit:
- local embedded provider;
- local HTTP provider;
- user-configured OpenAI-compatible remote provider.

No silent failover to a remote provider. Provider capability differences are exposed to callers.

## 9. Build strategy

- CMake builds portable core and host tests.
- macOS CI validates arm64 and x86_64 independently using native runners.
- Ubuntu CI validates Linux x86_64 host build even without a local Linux machine.
- First-release macOS artifacts are architecture-specific; do not label a build universal2 unless both slices are present and tested.
- CPU is the cross-device baseline. Metal/Vulkan are optional backends gated by runtime capability checks and per-architecture test evidence.
- Android uses Android NDK toolchain and JNI bridge.
- HarmonyOS uses DevEco Studio / HarmonyOS NDK toolchain and NAPI bridge.
- Platform SDK builds are separate jobs or documented manual gates until runners/toolchains are reproducibly available.

## 10. Third-party code

Prefer pinned upstream releases or immutable commit hashes.
Record license, version, source URL and local patches in `THIRD_PARTY_NOTICES.md`.
Do not copy source code into the repository without license review.

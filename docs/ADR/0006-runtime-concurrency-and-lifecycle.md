# ADR-0006: Runtime lifecycle, concurrency and synchronization

- Status: Accepted
- Date: 2026-12-31

## Context
The bootstrap `Runtime` mutated state and called the inference engine without synchronization. Concurrent `generate`, `unload_model`, and `shutdown` could race; `shutdown` could unload a model while generation was running; and `request.model_id` was not validated against the loaded model. Platform adapters (JNI, NAPI, HTTP) will call Runtime from worker threads, so lifecycle and concurrency guarantees must be explicit before llama.cpp integration.

## Decision

### State machine
Public states remain `Created`, `Ready`, `ModelLoaded`, `Busy`, `Stopping`, `Stopped`, `Error`.

- `load_model`: allowed from `Created`, `Ready`, `Error`. Rejected with `Busy` in `Busy`, `Stopping`, `Stopped`, or when a model is already loaded (`ModelLoaded`). Success → `ModelLoaded` and records the loaded model ID. Failure → `Error` with no model tracked as loaded (see ADR-0007 transactional load contract).
- `unload_model`: requires a loaded model (`ModelLoaded`, or `Error` after a failed unload when the model is still tracked); otherwise `NotFound`. Rejected with `Busy` while generating, while another model operation is active, or while stopping/stopped. Success → `Ready`; failure → `Error` while retaining loaded-model tracking so unload can be retried (see ADR-0007).
- `generate`: requires `ModelLoaded` with no active lifecycle operation; otherwise `NotFound` if no model is loaded or `request.model_id` does not match the loaded model, `InvalidArgument` for missing `request_id`/`model_id`/`messages`, and `Busy` if another generation is active or the runtime is stopping/stopped. While running, state is `Busy`. Success and cancellation return to `ModelLoaded`; engine errors (including exceptions) also return to `ModelLoaded` as request-scoped failures.
- `shutdown`: enters `Stopping`, requests cancellation of the active request, waits for active generation and model operations to finish (outside the callback thread), makes at most one final unload attempt if a model is tracked as loaded, then enters `Stopped` regardless of the unload result. Repeated or concurrent `shutdown` calls are safe and idempotent and do not retry a failed shutdown unload. Destruction is equivalent to `shutdown` followed by engine destruction.
- `cancel(request_id)`: no-op unless `request_id` matches the currently active generation; forwarded to the engine outside the internal lock; never throws. Cancellation is best-effort at the engine level and produces a `Cancelled` status when the engine reports it.

### Synchronization
- A single mutex guards Runtime state, model ID, activity flags, and shutdown coordination. A condition variable coordinates shutdown waiting.
- The mutex is never held while calling engine methods or user callbacks.
- Check-and-set of state/flags is atomic under the lock; engine calls run unlocked; results are committed under the lock with notifications.
- Engine ownership stays with `Runtime` (`std::unique_ptr`); the engine is destroyed only after active work drains. Callers must not invoke members concurrently with object destruction.
- Callbacks execute inside `IInferenceEngine::generate` on the generating thread, with Runtime in `Busy`. No callback occurs after `generate` returns. Callbacks may call `state()`, `cancel()`, `unload_model()` (returns `Busy`) and `shutdown()`; `shutdown()` called from the runtime's own callback records the stop request, requests cancellation, and returns without waiting, and the generation completion path finalizes teardown to `Stopped`.
- Public method signatures and the `RuntimeState` enum are unchanged.

## Consequences
- Concurrent `generate` calls are deterministically rejected with `Busy`; no queueing is introduced.
- Unload during generation is rejected with `Busy`; shutdown cancels and waits instead.
- Duplicate `load_model` returns `Busy`; unloading without a loaded model returns `NotFound`; generation errors keep the model loaded for retry or unload.
- Engine load/unload failure contracts and Runtime retry/teardown behavior are specified in ADR-0007.
- Engine implementations must make `cancel()` callable from another thread while `generate()` is active, and must not invoke the token callback after `generate()` returns.
- Tests use deterministic condition-variable coordination rather than sleeps.

## Rejected alternatives
- Holding the mutex across engine calls: blocks `cancel()` and can deadlock callbacks.
- Queuing concurrent generation requests: adds scheduling policy and latency semantics not required for bootstrap.
- Unloading synchronously inside `cancel()`: conflates request cancellation with model lifecycle.

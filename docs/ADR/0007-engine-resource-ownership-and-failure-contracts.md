# ADR-0007: Engine resource ownership and failure contracts

- Status: Accepted
- Date: 2026-12-31

## Context
Day 1 review found ambiguous engine failure semantics: a failed or throwing `load_model` could leave partially acquired resources, and `Runtime::unload_model()` discarded loaded-model tracking even when the engine reported failure. Platform adapters and future llama.cpp integration need deterministic ownership and cleanup rules before real model resources are managed.

## Decision

### Engine (`IInferenceEngine`) contract
1. **Transactional load failure**: if `load_model()` returns a non-OK status or throws, the engine must release all partially acquired model resources before returning/throwing and must remain in a well-defined unloaded state (`is_loaded() == false`). Retrying `load_model()` must be safe.
2. **Preserving unload failure**: if `unload_model()` returns a non-OK status or throws, the engine must leave the currently loaded model intact and still tracked as loaded. Retrying `unload_model()` must be safe.
3. **Destructor cleanup**: engine destruction must release any remaining model resources, including after failed load/unload attempts.
4. **Concurrency**: `cancel(request_id)` may be called from another thread while `generate()` is active; the token callback must not be invoked after `generate()` returns.
5. No public interface signatures are changed; these are behavioral requirements.

### Runtime consequences
- `load_model` failure/exception → state `Error`, Runtime records no loaded model, loaded model ID remains empty, and shutdown does not call `unload_model()` for that failed load. Retry `load_model` is allowed from `Error`.
- `unload_model` failure/exception → state `Error`, Runtime **retains** `engine_model_loaded_` and `loaded_model_id_` (resources may still exist). `generate` returns `NotFound`; duplicate load returns `Busy`. `unload_model` may be retried from `Error`; a successful retry clears tracking and moves to `Ready`.
- `shutdown` after a failed unload (or during an in-flight unload) makes at most one final unload attempt, clears tracking regardless of that attempt's result, and transitions to `Stopped`; engine destructor performs final cleanup. Repeated shutdown calls do not retry unload again.
- `Runtime` does not loop/retry unload internally; the engine's transactional unload contract makes a single external/shutdown retry safe.

## Consequences
- Tests cover returned failure and thrown exceptions for load/unload/generate, partial-load cleanup, retry recovery, and shutdown after failure.
- A future engine that cannot provide these guarantees must be documented and either adapted behind the interface or have this ADR revised.
- Unload failure is no longer a terminal "forget the model" condition; callers must retry unload or shutdown.

## Rejected alternatives
- Clearing loaded tracking on unload failure: loses knowledge of potentially live resources (rejected).
- Looping unload attempts inside shutdown: risks unbounded blocking and unsafe repeat calls.
- Throwing C++ exceptions out of Runtime lifecycle methods: callers use `Status`; exceptions are caught and mapped to `ErrorCode::Internal`.

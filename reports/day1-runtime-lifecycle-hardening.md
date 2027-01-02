# Day 1 Engineering Report — Runtime Lifecycle Hardening

Date: 2026-12-31
Branch: `feature/runtime-lifecycle-hardening`

## 1. Executive summary
Completed Runtime lifecycle and concurrency hardening on the existing C++17 core. Public API signatures and the `RuntimeState` enum are unchanged; only private synchronization members were added. Deterministic unit tests were added and all tests pass. No commit or push was made as part of this work step.

## 2. Original problems
- Runtime state and engine calls had no synchronization; concurrent generate/unload/shutdown could race.
- `shutdown` could unload a model while generation was active; destruction could overlap with active generation.
- `request.model_id` was not validated against the loaded model.
- Semantics for duplicate load, unload when nothing is loaded, and generation-failure recovery were undefined.
- Engine exceptions could leave the Runtime stuck in `Busy`.
- Only one test existed; concurrency and lifecycle cases were uncovered.

## 3. Design decisions
- Single `mutex` + `condition_variable` guarding state and flags; never held across engine calls or callbacks.
- Atomic check-and-set of state/flags under the lock; engine calls run unlocked; results committed under lock with notification.
- Concurrent `generate` immediately returns `Busy` (no queueing); `unload_model` during generation returns `Busy`.
- `shutdown` requests cancellation, waits for active operations, unloads at most once, and enters `Stopped`; concurrent/repeated calls are safe.
- `shutdown()` from inside a token callback returns without blocking; the generate completion path finalizes teardown, avoiding self-deadlock.
- Generation failure keeps `ModelLoaded` (request-scoped failure); load/unload failures enter `Error` and are recoverable by retry.
- Decisions recorded in ADR-0006.

## 4. Files modified
- `core/include/edgemind/runtime.h`
- `core/src/runtime.cpp`
- `CMakeLists.txt`
- `docs/API_CONTRACTS.md`
- `docs/ARCHITECTURE.md`

## 5. Files added
- `docs/ADR/0006-runtime-concurrency-and-lifecycle.md`
- `tests/unit/runtime_lifecycle_test.cpp`

## 6. Runtime lifecycle changes
- `load_model`: allowed from `Created/Ready/Error`; duplicate load in `ModelLoaded` returns `Busy`.
- `unload_model`: unloaded state returns `NotFound`; generation/stop states return `Busy`.
- `generate`: validates model ID (mismatch returns `NotFound`), fields, and active state; catches engine exceptions; success/cancellation/failure return to `ModelLoaded`.
- `cancel`: forwards to engine outside the lock only when matching the active request; otherwise no-op; never throws.
- `shutdown`: `Stopping -> cancel and wait -> unload once -> Stopped`; destruction performs the same sequence.

## 7. Concurrency guarantees
- One active generation per Runtime; model operations are serialized; lock is not held across callbacks.
- State is `Busy` during callbacks; no callback after `generate` returns; callbacks may call `state/cancel/unload/shutdown`.
- Runtime destruction waits for active generation and model operations before destroying the engine; concurrent member calls with destruction are disallowed.

## 8. New test coverage
`runtime_lifecycle_test` covers: generate before load, wrong model ID, normal load/unload, duplicate load, concurrent generation, unload during generation, shutdown during generation, repeated shutdown, cancellation during generation (including unknown ID), generation failure recovery, load failure recovery, callback reentrancy/lifetime, and destruction waiting for generation. All coordination uses condition variables, no sleeps. Repeated 20 times without failure.

## 9. Actual build results
`./scripts/build-host.sh`: success (x86_64 host, AppleClang 17.0.0, CMake 3.20.3). `git diff --check`: clean.

## 10. Actual test results
`ctest --test-dir build --output-on-failure`: 2/2 passed, 0 failed (`runtime_contract_test`, `runtime_lifecycle_test`).

## 11. Remaining limitations
- ThreadSanitizer not run; arm64 native and Linux CI not verified (host is Intel Mac).
- Engine must allow cross-thread `cancel()` and must not invoke callbacks after `generate` returns (documented in ADR-0006).
- `shutdown()` from a callback may return while state is still `Stopping`; observe `Stopped` via `state()`.
- No separate `ModelManager`, request queue, or async engine API introduced.

## 12. Recommended next task
Review and merge this branch; run the three-target CI; then implement the llama.cpp engine adapter satisfying ADR-0006 constraints.

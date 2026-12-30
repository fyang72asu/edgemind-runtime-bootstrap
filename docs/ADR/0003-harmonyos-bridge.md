# ADR-0003: HarmonyOS NEXT integration via ArkTS + Node-API

- Status: Accepted for technical spike; production acceptance pending device validation
- Date: 2026-12-30

## Context
HarmonyOS NEXT is treated as a native HarmonyOS target, not as an Android compatibility target.

## Decision
Use ArkTS/ArkUI for application UI and lifecycle. Use HarmonyOS NDK Node-API (NAPI) to expose a thin C++ bridge.
Keep inference and model management in the shared C++ core.

## Constraints
- Verify exact HarmonyOS SDK/API level and supported NAPI symbols.
- Verify C++17 library feature compatibility; avoid unverified standard-library facilities.
- Use documented async/thread-safe NAPI mechanisms for callbacks.
- Build and run a minimal NAPI smoke test before integrating llama.cpp.

## Consequences
The platform adapter is separate from JNI. A successful desktop build does not prove HarmonyOS compatibility.

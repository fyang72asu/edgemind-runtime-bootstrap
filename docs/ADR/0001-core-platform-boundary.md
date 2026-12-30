# ADR-0001: Platform-independent C++ core

- Status: Accepted
- Date: 2026-12-30

## Context
The product targets macOS, Android, HarmonyOS NEXT and Linux. Each platform has a different UI and lifecycle model.

## Decision
Implement a platform-independent C++17 core. Platform-specific code is limited to adapters:
- macOS/Linux: native executable/service adapter;
- Android: JNI;
- HarmonyOS NEXT: Node-API (NAPI) native module.

## Consequences
Positive:
- shared model/runtime logic;
- testable on macOS and Linux CI;
- mobile UI remains idiomatic.

Trade-offs:
- native bridge lifecycle and async callbacks require careful handling;
- C++ standard-library features must be verified against HarmonyOS NDK.

## Rejected alternatives
- Reimplement runtime separately in Kotlin and ArkTS: duplicates model lifecycle and engine logic.
- Put all application logic in C++: poor access to platform UI and lifecycle APIs.

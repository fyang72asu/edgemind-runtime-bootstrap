# ADR-0005: macOS arm64 and x86_64 are first-class targets

- Status: Accepted
- Date: 2026-12-30

## Context
EdgeMind is developed and tested on Macs, and the supported user base includes both Apple Silicon and Intel machines. A build on one architecture does not prove the other architecture works. Native dependencies and acceleration backends may differ.

## Decision
1. macOS arm64 and macOS x86_64 are separate first-class host targets from the first milestone.
2. The portable C++ core and CPU inference path are the baseline on both.
3. CI runs native builds/tests on separate arm64 and Intel runners.
4. Initial release artifacts are architecture-specific. Universal2 packaging is deferred until every dependency is available for both architectures and the combined binary is tested.
5. Metal and other acceleration backends are optional, capability-gated and independently validated; they are not part of the minimum compatibility promise.
6. A platform is not marked inference-ready until a real model load/generation smoke test has passed on that architecture.

## Consequences
- Additional CI minutes and release validation are required.
- Dependencies must be pinned and checked for both architectures.
- Developers must record architecture and toolchain information in bug reports and release notes.
- Intel support is maintained through explicit tests rather than relying on Rosetta.

## Rejected alternatives
- Apple Silicon-only development with an assumed Intel-compatible result.
- Universal2 binaries in the bootstrap phase, before dependency and packaging validation.

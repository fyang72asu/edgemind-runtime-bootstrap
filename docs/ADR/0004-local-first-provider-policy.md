# ADR-0004: Explicit local-first provider selection

- Status: Accepted
- Date: 2026-12-30

## Decision
Local inference is the default. Remote OpenAI-compatible providers are opt-in, explicitly configured and explicitly selected.
No automatic remote fallback is permitted.

## Consequences
- user data is not silently transmitted to remote services;
- callers must handle provider capability differences;
- API credentials require platform secure storage.

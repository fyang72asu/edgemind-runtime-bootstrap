# Instructions for all coding agents

## Project identity
EdgeMind Runtime is a local-first, cross-platform AI runtime. Current bootstrap targets:
macOS Apple Silicon (arm64), macOS Intel (x86_64), Android ARM64, HarmonyOS NEXT, and Linux through CI.

## Source of truth
Read these files before coding:
1. `docs/PRD.md`
2. `docs/PLATFORM_SUPPORT.md`
3. `docs/ADR/0005-macos-dual-architecture.md`
4. `docs/ARCHITECTURE.md`
5. `docs/ADR/0001-core-platform-boundary.md`
6. `docs/ADR/0002-engine-abstraction.md`
7. `docs/API_CONTRACTS.md`

If instructions conflict, stop and report the conflict. Do not silently reinterpret decisions.

## Mandatory engineering rules
- Keep `core/` platform-independent.
- Keep UI frameworks out of `core/`.
- Keep llama.cpp types out of public interfaces.
- Use C++17, but avoid newer library features not verified by the HarmonyOS NDK toolchain.
- Do not add a second inference engine in the bootstrap milestone.
- Do not add network listeners to the mobile app by default.
- Do not implement automatic remote fallback.
- Treat model output and tool-call arguments as untrusted input.
- Do not execute arbitrary shell commands from model output.
- Do not log API keys, prompts containing secrets, or private model paths.
- Prefer small, reviewable PRs.

## Task protocol
Before editing:
1. Summarize the task and affected files.
2. State assumptions and risks.
3. Identify acceptance tests.

After editing:
1. List changed files.
2. Show exact build/test commands and results.
3. Identify untested platform-specific behavior.
4. Do not claim a test passed unless it was actually run.

## Git protocol
- One task per branch.
- Do not force-push shared branches.
- Do not commit directly to `main`.
- Do not change public API without an ADR or explicit approval.
- Never commit credentials, signing files, model weights, or generated build artifacts.

## Agent permissions
Default to read-only for review agents. Ask the human before:
- deleting or moving large directory trees;
- changing public interfaces;
- changing dependencies or licenses;
- adding telemetry or external network behavior;
- changing signing, entitlement, or release settings.

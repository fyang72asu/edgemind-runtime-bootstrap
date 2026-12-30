# EdgeMind Runtime

Cross-platform, local-first AI runtime for macOS, Android, HarmonyOS NEXT and Linux.

**Bootstrap status:** architecture and build scaffold. This is not yet a complete inference server.
The first implementation milestone is a buildable C++ core contract, then llama.cpp integration,
then platform bridges.

## Current targets

| Target | First validation | Later work |
|---|---|---|
| macOS Apple Silicon (arm64) | Native CMake + C++ core; llama.cpp CPU baseline | Metal after backend validation |
| macOS Intel (x86_64) | Native CMake + C++ core; llama.cpp CPU baseline | Intel-specific acceleration only after validation |
| Android ARM64 | JNI bridge + on-device CPU inference | Vulkan and app UX |
| HarmonyOS NEXT | NAPI bridge + C++ native library | device-specific optimization |
| Linux x86_64 | GitHub Actions build | local/server deployment |
| Linux ARM64 | cross-build/device validation | edge boards |

## Non-goals for bootstrap

- No model weights are included.
- No custom inference engine is being written.
- No NPU support is promised.
- No automatic cloud fallback is allowed.
- No arbitrary shell/tool execution by the model.

## Build the core

Requirements: CMake 3.20+, C++17-capable compiler, Xcode Command Line Tools on macOS.

Native build for the current Mac architecture:

```bash
./scripts/build-host.sh
```

Optional explicit macOS target (cross-compilation requires a compatible SDK and all dependencies for that target):

```bash
MACOS_ARCH=arm64 ./scripts/build-host.sh
MACOS_ARCH=x86_64 ./scripts/build-host.sh
```

The first milestone publishes separate arm64 and x86_64 builds. A universal2 binary is intentionally deferred.

## Repository policy

1. `core/` must not depend on platform UI or platform SDKs.
2. Engine-specific types must not leak through public Runtime APIs.
3. Platform bridges are thin adapters; business logic stays in `core/`.
4. Every task has a testable acceptance criterion.
5. Never commit model files, API keys, signing credentials, or device logs containing secrets.
6. Never merge generated code without review and passing CI.

See:
- `docs/PRD.md`
- `docs/PLATFORM_SUPPORT.md`
- `docs/ARCHITECTURE.md`
- `docs/ADR/`
- `docs/API_CONTRACTS.md`
- `docs/ROADMAP_7_DAYS.md`
- `prompts/day-01.md` ... `prompts/day-07.md`
- `AGENTS.md`

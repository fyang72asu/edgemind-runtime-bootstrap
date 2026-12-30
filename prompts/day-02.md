# Day 2 Agent Prompt — CMake host build baseline

Read AGENTS.md and architecture/ADR files.

Goal:
Build the smallest platform-independent C++17 core on macOS.

Tasks:
1. Implement `Status`, `ErrorCode`, `ModelDescriptor`, request types and `IInferenceEngine`.
2. Implement a minimal Runtime lifecycle around an injected mock engine.
3. Add unit tests for generate-before-load, load, generate, unload and shutdown.
4. Configure CMake for macOS and Linux.
5. Keep all platform SDKs and llama.cpp headers out of core.
6. Avoid C++17 library facilities not verified on HarmonyOS NDK.

Acceptance:
- `cmake -S . -B build -DEDGEMIND_BUILD_TESTS=ON`
- `cmake --build build --parallel`
- `ctest --test-dir build --output-on-failure`
all pass on the available Mac.
- Linux CI is configured, even though no local Linux PC is available.

Do not implement HTTP or actual inference in this task.

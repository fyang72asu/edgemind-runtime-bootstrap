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

## Optional llama.cpp engine adapter (Day 3)

CPU-only llama.cpp integration lives under `engines/llama_cpp` and is disabled by default so Core builds without it.

```bash
cmake -S . -B build-llama -DCMAKE_BUILD_TYPE=Release -DEDGEMIND_BUILD_TESTS=ON \
  -DEDGEMIND_WITH_LLAMA_CPP=ON
cmake --build build-llama --parallel
ctest --test-dir build-llama --output-on-failure
```

- Pinned dependency: llama.cpp release `v1.3.0`, commit `f1abd29bce8675f9c57a8d970e8a520b37f87b2a` (MIT), fetched with CMake `FetchContent` (first configure needs network). Set `-DEDGEMIND_LLAMA_CPP_SOURCE_DIR=/path/to/llama.cpp` to use a local checkout of the same pin.
- CPU-only: Metal/CUDA/Vulkan/SYCL/RPC and llama tools/examples/server/tests are disabled. macOS arm64/x86_64 and Linux x86_64 target the same CPU path; validated locally on macOS x86_64 only.
- Adapter unit tests require no model. Real inference integration tests are optional and read `EDGEMIND_TEST_MODEL_PATH`; when unset, CTest reports the test as Skipped (exit 77), not Passed.

### Test model for integration validation

- File: `stories260K.gguf` (1.1 MB), from `https://huggingface.co/ggml-org/models/resolve/main/tinyllamas/stories260K.gguf`
- SHA-256: `270cba1bd5109f42d03350f60406024560464db173c0e387d91f0426d3bd256d`
- Provenance: ggml-org CI test models (`tinyllamas`); derived from TinyStories whose upstream model card states MIT license. Do not commit the model file to this repository.

```bash
EDGEMIND_TEST_MODEL_PATH=/path/to/stories260K.gguf ctest --test-dir build-llama --output-on-failure
```

See `docs/ADR/0008-llama-cpp-engine-adapter.md` for ownership, cancellation and limitations.

### macOS local inference example (Day 4)

The example drives the public `Runtime` API with `LlamaCppEngine` end-to-end: load, stream tokens, cancel from another thread, generate again, unload, reload, generate, and shut down.

```bash
cmake -S . -B build-llama -DCMAKE_BUILD_TYPE=Release -DEDGEMIND_BUILD_TESTS=ON \
  -DEDGEMIND_WITH_LLAMA_CPP=ON
cmake --build build-llama --parallel

# Pass the model path explicitly (or set EDGEMIND_TEST_MODEL_PATH instead):
./build-llama/edgemind_macos_local_runtime --model /path/to/stories260K.gguf
EDGEMIND_TEST_MODEL_PATH=/path/to/stories260K.gguf ./build-llama/edgemind_macos_local_runtime
```

- Models are never downloaded or committed by the example; a missing/unreadable path fails clearly.
- CPU-only and limited to the documented 2048-token context cap; no silent prompt truncation.
- Day 4 real-model integration test: `EDGEMIND_TEST_MODEL_PATH=/path/to/stories260K.gguf ctest --test-dir build-llama --output-on-failure` (`day4_macos_local_runtime_integration_test` skips with exit 77 when unset).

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

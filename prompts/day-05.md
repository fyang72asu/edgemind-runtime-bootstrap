# Day 5 Agent Prompt — llama.cpp dependency and macOS proof

Goal:
Integrate llama.cpp behind the engine abstraction on macOS only.

Tasks:
1. Inspect upstream llama.cpp license, current build instructions and dependency structure.
2. Select a stable release or immutable commit; document why and record the exact hash.
3. Prefer git submodule or a controlled CMake dependency; do not vendor source blindly.
4. Implement `LlamaCppEngine` in an engine-specific directory.
5. Ensure public core headers do not include llama.cpp headers.
6. Build on Apple Silicon with CPU support; Metal may be enabled if the host supports it.
7. Use a user-supplied GGUF model whose license permits the intended test.
8. Test model load, one generation, cancellation behavior and unload.
9. Record model name, source, license, quantization, context and benchmark settings.

Acceptance:
- macOS clean build;
- real GGUF generation;
- model metadata is not fabricated;
- third-party notices and dependency pin are recorded.

Do not add MNN or MLC in this task.

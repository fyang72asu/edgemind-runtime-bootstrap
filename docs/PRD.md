# Product Requirements Document — EdgeMind Runtime v2.0

- Status: Draft for implementation
- Owner: Solo founder
- Delivery style: AI-assisted, human-approved
- Product class: Open-source local AI runtime
- Initial release target: v0.1 bootstrap, followed by staged v0.5/v1.0

## 1. Product vision

Provide one stable runtime contract for running local language models and connecting applications
to local or explicitly configured OpenAI-compatible providers across macOS, Android, HarmonyOS NEXT
and Linux.

EdgeMind is not a new inference engine and is not initially a general-purpose AI desktop application.
It is the runtime, provider, model lifecycle and agent-execution foundation on which applications can be built.

## 2. Users

Primary:
- developers building offline/local-first AI applications;
- solo developers and small teams shipping AI features to multiple operating systems;
- users who want to choose local models or explicitly configured remote providers.

Secondary:
- edge-device integrators;
- open-source contributors.

## 3. Problems

- Different operating systems expose different native integration methods.
- Inference engines have different APIs and model packaging requirements.
- Applications become coupled to a specific engine or platform.
- Local and remote model providers behave differently.
- Agent tool execution requires validation and permission boundaries.

## 4. Product principles

1. Local-first: local inference is the default.
2. Explicit networking: no prompt is sent to a remote provider unless the user configures and selects it.
3. Engine-neutral public API: applications do not depend on llama.cpp types.
4. Thin platform adapters: UI and OS lifecycle remain native; inference logic remains in C++ core.
5. Capability-based: report what a device/backend actually supports; do not infer capabilities from platform names.
6. Safe by default: no arbitrary shell execution from model output.
7. Incremental portability: every platform claim requires build and device evidence.

## 5. Platform scope

### P0 — bootstrap
- macOS Apple Silicon (arm64): native build and tests; integrate llama.cpp after core contracts stabilize.
- macOS Intel (x86_64): native build and tests; CPU inference is the baseline.
- Treat arm64 and x86_64 as separate release/test targets; do not infer one architecture works because the other builds.
- Linux x86_64: CI build and tests; no local Linux host assumed.
- Common C++ core: configuration, model metadata, lifecycle contracts, engine interface.
- OpenAI-compatible contract specification.

### P1 — mobile native proof
- Android ARM64: Kotlin application calls C++ through JNI; CPU inference first.
- HarmonyOS NEXT: ArkTS/ArkUI calls C++ through HarmonyOS Node-API (NAPI); CPU inference first.
- Device lifecycle, cancellation, memory pressure and model-file handling.

### P2 — performance and expansion
- macOS Metal.
- Android Vulkan where supported and measured.
- Linux ARM64.
- Additional engines such as MNN or MLC only after a written ADR and compatibility test.
- Embeddings, multimodal models and NPU support are separate milestones.

## 6. MVP functional requirements

### FR-01 Runtime lifecycle
The runtime can be created, initialized, queried, shut down and safely destroyed.
Repeated shutdown must be safe.

### FR-02 Engine abstraction
The core defines an engine-neutral interface for model loading, unloading, generation and cancellation.
No engine-specific header appears in public core headers.

### FR-03 Model metadata
A model descriptor contains stable ID, display name, format, local path, architecture (if known),
quantization (if known), context limit (if known), checksum (if available), and source/license metadata.
Unknown values remain unknown; do not fabricate metadata.

### FR-04 Model lifecycle
The model manager validates descriptors and tracks `Unloaded`, `Loading`, `Loaded`, `Unloading`, `Error`.
The initial implementation may support one loaded model at a time.

### FR-05 Generation
A request includes model ID, messages/prompt representation, generation options and request ID.
The engine streams text deltas through a callback and reports terminal success, cancellation or error.

### FR-06 API compatibility
The service milestone exposes:
- `GET /v1/models`
- `POST /v1/chat/completions`
- `GET /health`

Streaming uses Server-Sent Events. Compatibility is defined by contract tests, not by endpoint naming alone.
Unsupported fields/features return explicit errors.

### FR-07 Provider configuration
The architecture allows local and user-configured OpenAI-compatible providers.
Secrets are stored in OS-appropriate secure storage, not plaintext project configuration.
Remote provider use is explicit; no automatic fallback.

### FR-08 Platform integration
Platform adapters expose async operations and do not block UI threads.
Native callbacks must not outlive their owning runtime/session.

### FR-09 Observability
Expose model state, load duration, prompt/evaluation timing where supported, token counts where available,
and errors. Avoid logging raw prompts or secrets by default.

### FR-10 Agent tools
A later milestone provides a registry of explicitly registered tools, JSON-schema validation,
timeouts, permission checks and auditable results. No arbitrary shell tool is enabled by default.

## 7. Non-functional requirements

- Core is C++17, with a conservative subset validated on HarmonyOS NDK.
- CMake is the native build system.
- Core unit tests run on macOS arm64, macOS x86_64 and Linux x86_64 CI.
- macOS artifacts are architecture-specific for the first milestone; universal2 packaging is deferred until dependency compatibility and signing are validated.
- Android and HarmonyOS require device-level smoke tests before being marked supported.
- Cancellation and shutdown must be deterministic.
- No model file is bundled in source releases.
- Third-party dependencies and model licenses are tracked separately.
- Default local HTTP binding is loopback only.
- No telemetry by default.

## 8. MVP acceptance criteria

A release candidate may be called v0.1 only when:
1. macOS arm64 builds from a clean checkout and passes core tests.
2. macOS x86_64 builds from a clean checkout and passes core tests.
3. Linux x86_64 CI builds and runs core tests.
4. Core lifecycle and mock-engine tests pass on all three host targets.
5. llama.cpp integration loads a user-supplied compatible GGUF model on each macOS architecture before that architecture is marked inference-ready.
6. CLI or local service can complete one request and stream a response.
7. `/v1/models`, `/v1/chat/completions`, and `/health` pass contract tests.
8. No remote provider is contacted unless explicitly configured and selected.
9. README documents exact tested OS, architecture, compiler and model.
10. Dependency/license inventory is published.

Android and HarmonyOS are not declared supported until each has a successful native build and real-device inference test.

## 9. Out of scope for v0.1

- model training/fine-tuning;
- distributed inference;
- multi-model parallel scheduling;
- automatic cloud fallback;
- NPU acceleration promises;
- multimodal UI;
- model marketplace;
- arbitrary agent shell execution;
- production-grade remote multi-user server.

## 10. Success metrics

Engineering:
- clean-build success on macOS and Linux CI;
- unit and API contract test pass rate;
- model load success and crash-free device smoke tests;
- reproducible benchmark reports.

Product:
- a third-party sample client can use the documented API;
- an application can switch between local and explicitly configured compatible providers without changing its business logic.

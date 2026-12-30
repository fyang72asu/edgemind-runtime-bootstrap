# Platform Support and Validation Matrix

Status labels: **Target** means planned; **Build-verified** means CI or local compilation passed; **Device-verified** means tested on a physical device; **Inference-verified** means a real model completed inference. Never promote a platform based on a different architecture.

| Platform | Architecture | Initial validation | Required evidence before support claim |
|---|---|---|---|
| macOS | Apple Silicon arm64 | Native build + unit tests | CI pass; llama.cpp CPU model load/generate smoke test before inference-ready claim |
| macOS | Intel x86_64 | Native build + unit tests | Intel CI pass; llama.cpp CPU model load/generate smoke test before inference-ready claim |
| Android | arm64-v8a | JNI bridge spike | Real-device install, native call, then model inference test |
| HarmonyOS NEXT | Device ABI confirmed from DevEco/device | ArkTS + NAPI spike | Native build, real-device call, then model inference test |
| Linux | x86_64 | Hosted CI only initially | CI build/test; physical deployment claim requires device/VM evidence |
| Linux | arm64 | Later cross-build/device validation | Toolchain build and real-device smoke test |

## macOS architecture policy

- The portable C++ core must compile on both `arm64` and `x86_64`.
- CPU inference is the baseline backend for both architectures.
- Hardware acceleration is an optional capability, not a platform promise.
- CI uses separate native runners for each architecture. Current GitHub-hosted runner labels are `macos-26` (arm64) and `macos-26-intel` (x86_64); verify labels before changing the workflow.
- The initial release produces separate architecture-specific artifacts. Universal2 packaging is deferred until every native dependency is available for both slices and the combined artifact is tested.
- On an Apple Silicon development Mac, Rosetta execution is not a substitute for native Intel CI. Likewise, an Intel Mac build does not validate arm64.

## Release evidence

Each release record must include OS version, CPU architecture, compiler/toolchain version, CMake version, enabled backend, dependency revision, test result and (for inference) model/license/quantization/context settings.

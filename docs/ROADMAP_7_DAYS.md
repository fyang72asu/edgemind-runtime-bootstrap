# Day 1–7 execution roadmap

## Day 1 — Repository and product baseline
Deliver: initial repo, PRD, ADR index, AGENTS.md, issue/PR templates.
Exit: clean git status, docs reviewed, no unresolved scope contradictions.

## Day 2 — Host build baseline
Deliver: CMake core library, mock engine contract test, macOS build.
Exit: clean configure/build/ctest on both macOS arm64 and x86_64 (native local or CI evidence).

## Day 3 — HarmonyOS NAPI spike
Deliver: DevEco Native C++ sample that ArkTS imports and invokes.
Exit: real HarmonyOS NEXT device returns a native function result.
Do not integrate llama.cpp until this passes.

## Day 4 — Android JNI spike
Deliver: minimal Android app loads native library and calls one C++ method.
Exit: real Android device returns native result; UI remains responsive.

## Day 5 — llama.cpp integration plan and prototype
Deliver: pinned dependency decision, macOS arm64 and x86_64 builds; model-load/generate smoke tests on both architectures before marking both inference-ready.
Exit: one user-supplied GGUF model generates output; record model license and benchmark.

## Day 6 — API contract and host service skeleton
Deliver: API schema, compatibility matrix, /health and /v1/models skeleton.
Exit: contract tests pass; unsupported routes return explicit errors.

## Day 7 — Review and sprint gate
Deliver: architecture review, risk register, issue backlog, next 2-week plan.
Exit: all platform claims backed by build/device evidence; scope for next sprint approved.

# Day 3 Agent Prompt — HarmonyOS NEXT NAPI spike

You are the HarmonyOS native integration agent.

First inspect the exact installed DevEco Studio version, HarmonyOS SDK/API level,
NDK toolchain and the target physical device. Do not assume API versions.

Goal:
Prove ArkTS can call a minimal C++ native function on a real HarmonyOS NEXT device.

Tasks:
1. Create or inspect a Native C++ HarmonyOS project using the installed DevEco template.
2. Implement one NAPI-exported function such as `nativeGetVersion()`.
3. Import the native module from ArkTS and display the returned string.
4. Add correct CMake linkage and module registration using the installed SDK template.
5. Record ABI, API level, toolchain version, device model and exact build/run steps.
6. Verify NAPI async/thread-safe approach for future long-running inference; do not call ArkTS callbacks from arbitrary worker threads.
7. Do not integrate llama.cpp yet.

Acceptance:
- app builds and installs on the real device;
- ArkTS invokes C++ and receives expected result;
- no UI-thread blocking;
- documented SDK/API compatibility and limitations.

If a toolchain or API is unsupported, stop and report evidence rather than inventing a workaround.

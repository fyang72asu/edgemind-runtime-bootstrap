# Day 4 Agent Prompt — Android JNI spike

Goal:
Prove the shared C++ library can be loaded and called from a real Android ARM64 device.

Tasks:
1. Inspect installed Android Studio, NDK, Gradle and target device API/ABI.
2. Create a minimal Kotlin app and CMake native library.
3. Export a JNI function returning EdgeMind version/build information.
4. Call it from Kotlin on a background-safe path.
5. Record ABI, OS version, NDK version and build steps.
6. Keep inference out of this task.

Acceptance:
- APK builds and installs on real ARM64 Android device;
- JNI call returns expected value;
- no C++ core dependency on Android headers;
- exact build and test evidence documented.

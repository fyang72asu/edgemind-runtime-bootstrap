#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-${ROOT}/build}"
CMAKE_ARGS=(-S "${ROOT}" -B "${BUILD_DIR}"
  -DCMAKE_BUILD_TYPE="${BUILD_TYPE:-Release}"
  -DEDGEMIND_BUILD_TESTS=ON)

if [[ "$(uname -s)" == "Darwin" && -n "${MACOS_ARCH:-}" ]]; then
  case "${MACOS_ARCH}" in
    arm64|x86_64) CMAKE_ARGS+=("-DCMAKE_OSX_ARCHITECTURES=${MACOS_ARCH}") ;;
    *) echo "Unsupported MACOS_ARCH='${MACOS_ARCH}'. Use arm64 or x86_64." >&2; exit 2 ;;
  esac
  echo "Requested macOS target architecture: ${MACOS_ARCH}"
  echo "Note: cross-compiling requires a matching SDK and architecture-compatible dependencies."
else
  echo "Building for host architecture: $(uname -m)"
fi

cmake "${CMAKE_ARGS[@]}"
cmake --build "${BUILD_DIR}" --parallel
ctest --test-dir "${BUILD_DIR}" --output-on-failure

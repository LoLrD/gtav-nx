#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
RENUT="${RENUT:-ON}"

if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT/app" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF \
    -DREXGLUE_USE_VULKAN=ON "-DREXSDK_DIR=$ROOT/sdk" "-DREXGLUE_ROOT=$ROOT/sdk" "-DBANJO_RENUT_RENDERER=$RENUT" \
    "-DBANJO_GLSLANG_VALIDATOR=$ROOT/out/glslang/StandAlone/glslangValidator" -DBANJO_DEKO3D_HOST_SHADERS_HOST=ON \
    -DCMAKE_CXX_FLAGS=-DREX_FLOAT_LOADS_INTEGER "-DPython3_EXECUTABLE=$ROOT/out/venv/bin/python"
fi
cmake --build "$BUILD" -j "$(sysctl -n hw.ncpu)" "$@"

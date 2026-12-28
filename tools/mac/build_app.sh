#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "build_app $(basename "$ROOT")"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
RENUT="${RENUT:-ON}"

CACHE=()
if command -v ccache > /dev/null; then
  LAUNCHER="/usr/bin/env;CCACHE_DIR=$(cd "$ROOT/.." && pwd)/ccache;ccache"
  CACHE=("-DCMAKE_C_COMPILER_LAUNCHER=$LAUNCHER" "-DCMAKE_CXX_COMPILER_LAUNCHER=$LAUNCHER"
    -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON)
fi

if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT/app" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF \
    -DREXGLUE_USE_VULKAN=ON "-DREXSDK_DIR=$ROOT/sdk" "-DREXGLUE_ROOT=$ROOT/sdk" "-DBANJO_RENUT_RENDERER=$RENUT" \
    "-DBANJO_GLSLANG_VALIDATOR=$ROOT/out/glslang/StandAlone/glslangValidator" -DBANJO_DEKO3D_HOST_SHADERS_HOST=ON -DGTAV_ONLINE=ON \
    -DCMAKE_CXX_FLAGS=-DREX_FLOAT_LOADS_INTEGER "-DPython3_EXECUTABLE=$ROOT/out/venv/bin/python" ${CACHE[@]+"${CACHE[@]}"}
fi
export POST_CODEGEN_JOBS="${POST_CODEGEN_JOBS:-$(sysctl -n hw.ncpu)}"
export CODEGEN_CACHE="${CODEGEN_CACHE-$(cd "$ROOT/.." && pwd)/codegen-cache}"
source "$ROOT/tools/mac/dxc_cache.sh"
cmake --build "$BUILD" -j "${JOBS:-6}" "$@"

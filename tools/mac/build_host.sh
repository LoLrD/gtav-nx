#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "build_host $(basename "$ROOT")"
BUILD="$ROOT/out/host"

CACHE=()
if command -v ccache > /dev/null; then
  LAUNCHER="/usr/bin/env;CCACHE_DIR=$(cd "$ROOT/.." && pwd)/ccache;ccache"
  CACHE=("-DCMAKE_C_COMPILER_LAUNCHER=$LAUNCHER" "-DCMAKE_CXX_COMPILER_LAUNCHER=$LAUNCHER"
    -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON)
fi

if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT/sdk" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF ${CACHE[@]+"${CACHE[@]}"}
fi
cmake --build "$BUILD" --target "${1:-rexglue}" -j "$(sysctl -n hw.ncpu)"

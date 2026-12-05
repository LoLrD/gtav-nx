#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$ROOT/out/host"

if [ ! -f "$BUILD/CMakeCache.txt" ]; then
  cmake -S "$ROOT/sdk" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF
fi
cmake --build "$BUILD" --target "${1:-rexglue}" -j "$(sysctl -n hw.ncpu)"

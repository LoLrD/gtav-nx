#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$ROOT/out/deko3d_tools"

mkdir -p "$OUT/spirv-cross-build" "$OUT/uam-build"
if [ $# -gt 0 ] || [ ! -x "$OUT/spirv-cross-build/spirv-cross" ]; then
  SPIRV_CROSS_SRC="${1:?give the folder of SPIRV-Cross at the commit named in tools/docker/Dockerfile}"
  cmake -S "$SPIRV_CROSS_SRC" -B "$OUT/spirv-cross-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DSPIRV_CROSS_ENABLE_TESTS=OFF -DSPIRV_CROSS_SHARED=OFF -DSPIRV_CROSS_ENABLE_C_API=OFF
  ninja -C "$OUT/spirv-cross-build" spirv-cross
fi
cmake -S "$ROOT/app/thirdparty/uam" -B "$OUT/uam-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5
ninja -C "$OUT/uam-build" uam_tool
"$OUT/uam-build/uam" --version

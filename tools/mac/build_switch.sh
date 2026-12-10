#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "build_switch $(basename "$ROOT")"
IMAGE="${DEVKITA64_IMAGE:-gtav-ultimate-build}"
BUILD="${BUILD_DIR:-$ROOT/app/out/switch}"
JOBS="${JOBS:-6}"
HOST_SHADERS="${HOST_SHADERS:-$ROOT/app/out/mac/renut_gpu/host_shaders}"
CONFIGURE_ARGS="${CONFIGURE_ARGS:-}"

docker info > /dev/null 2>&1 || orbctl start > /dev/null 2>&1 || true
docker info > /dev/null 2>&1 || { echo "the Docker daemon is not running" >&2; exit 1; }
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
  docker build -t "$IMAGE" - <<'DOCKERFILE'
FROM devkitpro/devkita64:20260219
RUN apt-get update && apt-get install -y --no-install-recommends glslang-tools && rm -rf /var/lib/apt/lists/*
DOCKERFILE
fi
ls "$HOST_SHADERS"/*.deko3d.h > /dev/null 2>&1 || {
  echo "no deko3d host shaders in $HOST_SHADERS: build the Mac app with -DBANJO_DEKO3D_HOST_SHADERS_HOST=ON" >&2
  exit 1
}
[ -f "$ROOT/app/out/renut_switch/shader_cache_switch.cpp" ] || { echo "no shader package: run tools/mac/switch_shaders.sh" >&2; exit 1; }

docker run --rm -v "$ROOT:$ROOT" -w "$ROOT" -e ROOT="$ROOT" -e BUILD="$BUILD" -e JOBS="$JOBS" \
  -e HOST_SHADERS="$HOST_SHADERS" -e CONFIGURE_ARGS="$CONFIGURE_ARGS" "$IMAGE" bash -euo pipefail -c '
    if [ ! -f "$BUILD/CMakeCache.txt" ]; then
      cmake -S app -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/switch/cmake/switch-devkitA64.cmake" -DDEVKITPRO=/opt/devkitpro \
        -DREXSDK_DIR="$ROOT/sdk" -DPYTHON_EXECUTABLE=/usr/bin/python3 -DPython3_EXECUTABLE=/usr/bin/python3 \
        -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator -DBANJO_PREBUILT_HOST_SHADERS="$HOST_SHADERS" \
        $CONFIGURE_ARGS
    fi
    cmake --build "$BUILD" -j "$JOBS" "$@"
  ' bash "$@"
ls -la "$BUILD"/*.nro

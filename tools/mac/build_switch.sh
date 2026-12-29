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
LTO_JOBS="${LTO_JOBS:-8}"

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

CONT_ROOT=/gtav-nx
case "$BUILD" in
  "$ROOT"/*) CONT_BUILD="$CONT_ROOT/${BUILD#$ROOT/}" ;;
  *) echo "BUILD_DIR must be inside $ROOT (got $BUILD)" >&2; exit 1 ;;
esac
case "$HOST_SHADERS" in
  "$ROOT"/*) CONT_HOST_SHADERS="$CONT_ROOT/${HOST_SHADERS#$ROOT/}" ;;
  *) echo "HOST_SHADERS must be inside $ROOT (got $HOST_SHADERS)" >&2; exit 1 ;;
esac

EXTRA_MOUNTS=()
if [ "$ROOT" != "$CONT_ROOT" ]; then
  EXTRA_MOUNTS=(-v "$ROOT/app/out/renut_switch:$ROOT/app/out/renut_switch:ro")
fi
GIT_FOLDER="$(git -C "$ROOT" rev-parse --path-format=absolute --git-common-dir)"
if [ "$GIT_FOLDER" != "$ROOT/.git" ]; then EXTRA_MOUNTS+=(-v "$GIT_FOLDER:$GIT_FOLDER:ro"); fi

LTO_CACHE="$BUILD/lto-cache"
LINKS=1
if [ $# -gt 0 ] || [ "${OBJECTS_ONLY:-0}" = 1 ]; then LINKS=0; fi
if [ "$LINKS" = 1 ]; then
  if [ -e "$LTO_CACHE/unfinished" ]; then
    echo "the last link did not end: its cache is emptied"
    rm -rf "${LTO_CACHE:?}"
  fi
  mkdir -p "$LTO_CACHE"
  touch "$LTO_CACHE/unfinished"
fi
docker run --rm -v "$ROOT:$CONT_ROOT" ${EXTRA_MOUNTS[@]+"${EXTRA_MOUNTS[@]}"} -w "$CONT_ROOT" -e ROOT="$CONT_ROOT" -e BUILD="$CONT_BUILD" -e JOBS="$JOBS" \
  -e HOST_SHADERS="$CONT_HOST_SHADERS" -e CONFIGURE_ARGS="$CONFIGURE_ARGS" -e LTO_JOBS="$LTO_JOBS" -e OBJECTS_ONLY="${OBJECTS_ONLY:-0}" "$IMAGE" bash -euo pipefail -c '
    if [ -n "$CONFIGURE_ARGS" ] && [ "$(cat "$BUILD/configure.args" 2> /dev/null)" != "$CONFIGURE_ARGS" ]; then
      rm -f "$BUILD/CMakeCache.txt"
    fi
    if [ ! -f "$BUILD/CMakeCache.txt" ]; then
      cmake -S app -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/switch/cmake/switch-devkitA64.cmake" -DDEVKITPRO=/opt/devkitpro \
        -DREXSDK_DIR="$ROOT/sdk" -DPYTHON_EXECUTABLE=/usr/bin/python3 -DPython3_EXECUTABLE=/usr/bin/python3 \
        -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator -DBANJO_PREBUILT_HOST_SHADERS="$HOST_SHADERS" \
        $CONFIGURE_ARGS
    fi
    if [ -n "$CONFIGURE_ARGS" ]; then printf "%s\n" "$CONFIGURE_ARGS" > "$BUILD/configure.args"; fi
    if ! grep -qx "BANJO_SWITCH_LTO_JOBS:STRING=$LTO_JOBS" "$BUILD/CMakeCache.txt"; then
      cmake -DBANJO_SWITCH_LTO_JOBS="$LTO_JOBS" "$BUILD"
    fi
    if [ "$OBJECTS_ONLY" = 1 ]; then
      set -- --target $(ninja -C "$BUILD" -t inputs renut | grep -E "^[^/].*\.(obj|a)$")
    fi
    cmake --build "$BUILD" -j "$JOBS" "$@"
  ' bash "$@"
[ "$LINKS" = 0 ] || rm -f "$LTO_CACHE/unfinished"
[ $# -gt 0 ] || [ "${OBJECTS_ONLY:-0}" = 1 ] || ls -la "$BUILD"/*.nro

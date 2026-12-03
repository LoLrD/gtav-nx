#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PGO="${PGO:-OFF}"
LTO="${LTO:-OFF}"
LTO_JOBS="${LTO_JOBS:-auto}"
CODE_BLOCKS="${CODE_BLOCKS:-ON}"
MALLOC_CACHE="${MALLOC_CACHE:-ON}"
PLAIN_MEMORY="${PLAIN_MEMORY:-ON}"
FP_CONTRACT="${FP_CONTRACT:-off}"
SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$ROOT" log -1 --format=%ct)}"
case "$PGO" in
  OFF) NRO_OUT="${NRO_OUT:-out/nx}" ;;
  GENERATE) NRO_OUT="${NRO_OUT:-out/nx-pgo-gen}" ;;
  USE) NRO_OUT="${NRO_OUT:-out/nx-pgo-use}" ;;
  *) echo "error: PGO must be OFF, GENERATE or USE" >&2; exit 1 ;;
esac
JOBS="${JOBS:-8}"
SHADERS="${GTAV_NATIVE_SHADERS:-$ROOT/build/mac/native_shaders}"

[[ -f "$ROOT/gtav/generated/rexglue.cmake" ]] || { echo "error: gtav/generated missing; run codegen" >&2; exit 1; }
[[ -f "$SHADERS/native_blit_shaders.h" ]] || { echo "error: native shader headers missing in $SHADERS (build for macOS first)" >&2; exit 1; }
SHADERS="$(cd "$SHADERS" && pwd -P)"
source "$ROOT/tools/switch/docker.sh"
ensure_image

docker run --rm -v "$ROOT:$ROOT" -w "$ROOT" \
  -e NRO_OUT="$NRO_OUT" -e JOBS="$JOBS" -e PGO="$PGO" -e LTO="$LTO" -e LTO_JOBS="$LTO_JOBS" -e CODE_BLOCKS="$CODE_BLOCKS" -e MALLOC_CACHE="$MALLOC_CACHE" -e PLAIN_MEMORY="$PLAIN_MEMORY" -e FP_CONTRACT="$FP_CONTRACT" -e ROOT="$ROOT" -e SOURCE_DATE_EPOCH="$SOURCE_DATE_EPOCH" -e SHADERS="$SHADERS" "$IMAGE" bash -euo pipefail -c '
    cmake -S gtav -B "$NRO_OUT" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/switch/cmake/switch-devkitA64.cmake" \
      -DDEVKITPRO=/opt/devkitpro -DREXSDK_DIR="$ROOT/sdk" -DREXGLUE_BUILD_TESTS=OFF \
      -DGTAV_PREBUILT_NATIVE_SHADERS="$SHADERS" -DGTAV_PGO="$PGO" \
      -DGTAV_SWITCH_LTO="$LTO" -DGTAV_SWITCH_LTO_JOBS="$LTO_JOBS" \
      -DREXGLUE_SWITCH_CODE_BLOCKS="$CODE_BLOCKS" -DREXGLUE_SWITCH_MALLOC_CACHE="$MALLOC_CACHE" \
      -DGTAV_PLAIN_GUEST_MEMORY="$PLAIN_MEMORY" -DGTAV_SWITCH_FP_CONTRACT="$FP_CONTRACT"
    cmake --build "$NRO_OUT" -j "$JOBS" -- -k 0
  '
echo "ok: $ROOT/$NRO_OUT/gtav.nro"

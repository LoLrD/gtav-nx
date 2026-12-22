#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo "usage: tools/mac/switch_symbols.sh [built]" >&2
  echo "  no argument  compile the files changed since the last NRO of BUILD_DIR, then look for undefined symbols" >&2
  echo "  built        look at the objects of BUILD_DIR as they are, before the link" >&2
  echo "  BUILD_DIR=<folder>  a build folder with a finished NRO (default: app/out/switch-pgo-use here, else in ../port)" >&2
  echo "  SINCE=<commit>      the commit the objects were built from (default: read from its NRO)" >&2
  exit 2
}
case "${1:-}" in "" | built) ;; *) usage ;; esac

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/light.lock}" HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$HOME/work/gtav/light.queue}"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "switch_symbols $(basename "$ROOT")"
IMAGE="${DEVKITA64_IMAGE:-gtav-ultimate-build}"
BUILD="$ROOT/app/out/switch-pgo-use"
[ -f "$BUILD/renut.nro" ] || BUILD="$ROOT/../port/app/out/switch-pgo-use"
BUILD="$(cd "${BUILD_DIR:-$BUILD}" && pwd -P)"
MAIN="${BUILD%/app/out/*}"
CONT_BUILD="/gtav-nx/app/out/$(basename "$BUILD")"
GENERATED="$ROOT/app/generated"
[ -f "$GENERATED/rexglue.cmake" ] || GENERATED="$MAIN/app/generated"
DUMP="$(cd "$ROOT/out/renut_shader_dump" && pwd -P)"
mkdir -p "$ROOT/app/out" "$ROOT/app/generated"

CHANGED=""
MOUNT="$CONT_BUILD"
if [ $# = 0 ]; then
  MOUNT=/base
  SINCE="${SINCE:-$(grep -a -o -m1 -E 'switch build [0-9a-f]+' "$BUILD/renut.nro" | sed 's/.* //')}" \
    || { echo "no commit in $BUILD/renut.nro: set SINCE" >&2; exit 1; }
  CHANGED="$(git -C "$ROOT" diff --name-only "$SINCE"; git -C "$ROOT" ls-files --others --exclude-standard)"
  echo "changed since $SINCE: $(wc -w <<< "$CHANGED" | tr -d ' ') files"
fi

nice -n 5 docker run --rm -i -v "$ROOT:/gtav-nx:ro" --tmpfs /gtav-nx/app/out --tmpfs /gtav-nx/app/generated \
  -v "$BUILD:$MOUNT:ro" -v "$GENERATED:/generated:ro" -v "$DUMP:$DUMP:ro" \
  -v "$MAIN/app/out/renut_switch:/gtav-nx/app/out/renut_switch:ro" \
  -v "$MAIN/app/out/mac/renut_gpu/host_shaders:/gtav-nx/app/out/mac/renut_gpu/host_shaders:ro" \
  -e BUILD="$CONT_BUILD" -e JOBS="${JOBS:-4}" -e CHANGED="$CHANGED" "$IMAGE" python3 - "$@" < "$ROOT/tools/mac/switch_symbols.py"

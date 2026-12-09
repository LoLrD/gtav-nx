#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "console_build $(basename "$ROOT")"
LOGS="$ROOT/out/console_build"
cd "$ROOT"
mkdir -p "$LOGS"

step() {
  local name="$1" start=$SECONDS
  shift
  if ! "$@" > "$LOGS/$name.log" 2>&1; then
    echo "$name failed: $LOGS/$name.log" >&2
    return 1
  fi
  echo "$name: $(( (SECONDS - start + 30) / 60 )) min"
}

step codegen tools/mac/build_app.sh --target renut_codegen
[ "${SHADERS:-0}" = 0 ] || step shaders tools/mac/switch_shaders.sh
step cache tools/mac/console.sh cache &
cache_pid=$!
step nro env BUILD_DIR="$ROOT/app/out/switch-lto" CONFIGURE_ARGS="$(cat tools/mac/switch_release.args)" \
  tools/mac/build_switch.sh
wait "$cache_pid"

name="$(date +%F)-$(git rev-parse --short=8 HEAD)"
[ -z "$(git status --porcelain --untracked-files=no)" ] || name="$name-dirty"
out="$ROOT/out/console_builds/$name"
mkdir -p "$out"
cp -p app/out/switch-lto/renut.nro app/out/switch-lto/renut.map app/out/switch-lto/renut.stripped.elf "$out/"
echo "NRO: $out/renut.nro"
[ "${MAC:-0}" = 0 ] || step mac tools/mac/build_app.sh

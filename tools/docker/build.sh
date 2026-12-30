#!/usr/bin/env bash
set -euo pipefail

ROOT=/gtav-nx
SELF=tools/docker/build.sh

if [ "${BASH_SOURCE[0]}" = "/src/$SELF" ]; then
  rsync -rlp --checksum --delete --exclude=__pycache__ --exclude=/out --exclude=/app/out \
    --exclude=/app/assets --exclude=/app/generated /src/ "$ROOT/"
  exec bash "$ROOT/$SELF" "$@"
fi

if [ "$(realpath "${BASH_SOURCE[0]}")" != "$ROOT/$SELF" ]; then
  echo "Build in the folder $ROOT only: the profile of the game's speed fits no other path (docs/building-gtav.md)." >&2
  exit 1
fi

DATA="${DATA:-/data}"
PACKED="${PACKED:-/out/gtav-data}"
OUT="$ROOT/out/docker"
SD=out/sd/switch/gtav-nx
LOGS="$OUT/logs"
LOGS_NAME="${LOGS_NAME:-out/docker/logs}"
PY=/opt/venv/bin/python
PGO="${PGO:-use}"
NRO_BUILD=app/out/switch-release
[ "$PGO" != generate ] || NRO_BUILD=app/out/switch-pgo-gen
export HEAVY_LOCK_HELD=1
export PATH="/opt/devkitpro/tools/bin:$PATH"

case "$(uname -m)" in
  aarch64 | arm64) ARCH=arm64 ;;
  *) ARCH=x64 ;;
esac

if [ -z "${JOBS:-}" ]; then
  JOBS=$(( $(awk '/^MemTotal/ {print $2}' /proc/meminfo) / 2500000 ))
  [ "$JOBS" -le "$(nproc)" ] || JOBS="$(nproc)"
  [ "$JOBS" -ge 1 ] || JOBS=1
fi
export JOBS DATA PACKED

cd "$ROOT"

declare -A TITLE=(
  [unpack]="Unpacking your discs and the title update"
  [tools]="Building the tools"
  [codegen]="Translating the game's code"
  [shaders]="Translating the game's shaders"
  [nro]="Building the Switch program"
  [cache]="Making the shader cache"
  [pack]="Packing the game's archives for the Switch"
)
declare -A MINUTES=([unpack]=5 [tools]=9 [codegen]=80 [shaders]=9 [nro]=33 [cache]=135 [pack]=15)
LINK_MINUTES=12
SPEED=100

left() {
  local minutes=$(( ($1 + 59) / 60 ))
  [ "$minutes" -le 10 ] || minutes=$(( (minutes + 4) / 5 * 5 ))
  if [ "$minutes" -ge 60 ]; then
    echo "about $(( minutes / 60 )) h $(( minutes % 60 )) min left"
  else
    echo "about $minutes min left"
  fi
}

counted() {
  if [ "$1" = pack ]; then
    [ -d "$PACKED" ] || return 0
    echo "$(du -sm "$PACKED" | cut -f1)/$(du -scm "$DATA/game" "$DATA/update" "$DATA/user" | tail -n 1 | cut -f1)"
  elif [ "$1" = nro ] || [ "$1" = cache ]; then
    grep -oE '^(\[| +)[0-9]+/[0-9]+(\]|$)' "$LOGS/$1.log" | tail -n 1 | tr -d '[] ' || true
  fi
}

progress() {
  local name="$1" spent="$2" rest at made all percent="" after=0 later
  rest=$(( MINUTES[$name] * 60 * SPEED / 100 - spent ))
  [ "$rest" -ge 60 ] || rest=60
  [ "$name" != nro ] || after=$(( LINK_MINUTES * 60 * SPEED / 100 ))
  at="$(counted "$name")"
  made="${at%/*}" all="${at#*/}"
  if [ -n "$at" ] && [ "$made" -lt "$all" ]; then
    percent=", $(( made * 100 / all ))%"
    [ "$(( made * 20 ))" -lt "$all" ] || rest=$(( spent * (all - made) / made + after ))
  fi
  for later in "${STEPS[@]:$STEP}"; do
    rest=$(( rest + MINUTES[$later] * 60 * SPEED / 100 ))
  done
  echo "[$STEP/${#STEPS[@]}] ${TITLE[$name]}$percent, $(left "$rest")"
}

interrupted() {
  trap '' INT TERM
  if [ -n "${CHILD:-}" ]; then
    kill -TERM -- "-$CHILD" 2> /dev/null || true
    wait "$CHILD" 2> /dev/null || true
  fi
  printf '\nStopped. Run the same command again: it goes on from here.\n' >&2
  exit 130
}

attempt() {
  local name="$1" start=$SECONDS shown=-300 code=0
  setsid bash "$SELF" --step "$name" > "$LOGS/$name.log" 2>&1 &
  CHILD=$!
  while kill -0 "$CHILD" 2> /dev/null; do
    if [ -t 1 ]; then
      printf '\r\033[K%s' "$(progress "$name" $(( SECONDS - start )))"
    elif [ $(( SECONDS - start - shown )) -ge 300 ]; then
      progress "$name" $(( SECONDS - start ))
      shown=$(( SECONDS - start ))
    fi
    sleep 5 &
    wait $! || true
  done
  [ ! -t 1 ] || printf '\r\033[K'
  wait "$CHILD" || code=$?
  CHILD=""
  return "$code"
}

step() {
  local name="$1" start=$SECONDS spent
  STEP=$(( STEP + 1 ))
  until attempt "$name"; do
    if [ "$JOBS" -gt 1 ] && grep -qE 'Killed|out of memory|Cannot allocate memory' "$LOGS/$name.log"; then
      JOBS=$(( JOBS / 2 ))
      echo "The computer ran out of memory. Trying this step again, slower (JOBS=$JOBS)."
      continue
    fi
    tail -n 30 "$LOGS/$name.log" >&2
    printf '\nThis step failed: %s. The lines above are the end of its log, %s\n' "${TITLE[$name]}" "$LOGS_NAME/$name.log" >&2
    exit 1
  done
  spent=$(( SECONDS - start ))
  echo "[$STEP/${#STEPS[@]}] ${TITLE[$name]}: done in $(( (spent + 30) / 60 )) min"
  if [ "$name" != unpack ] && [ $(( spent * 4 )) -gt $(( MINUTES[$name] * 60 )) ]; then
    SPEED=$(( spent * 100 / (MINUTES[$name] * 60) ))
  fi
}

run_steps() {
  local name
  STEPS=("$@")
  STEP=0
  mkdir -p "$OUT" "$LOGS"
  trap interrupted INT TERM
  for name in "${STEPS[@]}"; do
    step "$name"
  done
}

signature() {
  cat "$@" | sha256sum | cut -c1-64
}

unchanged() {
  if [ "$(cat "$OUT/$1.sig" 2> /dev/null)" = "$2" ]; then
    echo "$1: nothing changed"
    return 0
  fi
  : > "$OUT/$1.sig"
  return 1
}

configure() {
  local source="$1" build="$2" sig
  shift 2
  sig="$({
    printf '%s\n' "$source" "$@"
    find app sdk tools/switch \( -path app/out -o -path app/generated -o -path sdk/out \) -prune -o \
      -type f \( -name CMakeLists.txt -o -name '*.cmake' \) -print | sort | xargs cat
  } | signature)"
  if [ -f "$build/build.ninja" ] && [ "$(cat "$build/configure.sig" 2> /dev/null)" = "$sig" ]; then
    return 0
  fi
  rm -f "$build/CMakeCache.txt" "$build/configure.sig"
  cmake -S "$source" -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release "$@"
  echo "$sig" > "$build/configure.sig"
}

drop_old_objects() {
  local build="$1" sig
  sig="$(find pgo-inplace tools/docker/Dockerfile -type f | sort | xargs cat | signature)"
  if [ -d "$build" ] && [ "$(cat "$build/objects.sig" 2> /dev/null)" != "$sig" ]; then
    echo "a new profile or compiler: every object is built again"
    find "$build" -name '*.obj' -delete
  fi
  mkdir -p "$build"
  echo "$sig" > "$build/objects.sig"
}

unpack() {
  "$PY" tools/docker/game_folder.py unpack /data "$DATA"
  "$PY" tools/check_game_data.py "$DATA"
}

tools() {
  local name
  mkdir -p app/assets
  for name in default.xex default.xexp; do
    cmp -s "$DATA/game/$name" "app/assets/$name" || cp "$DATA/game/$name" app/assets/
  done
  configure sdk "$OUT/host" -DREXGLUE_ENABLE_TRACY=OFF -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
  cmake --build "$OUT/host" --target rexglue -j "$JOBS"
  local dxc=app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin
  mkdir -p "$dxc/bin/$ARCH" "$dxc/lib/$ARCH"
  cp /opt/dxc/bin/dxc-linux "$dxc/bin/$ARCH/"
  cp -P /opt/dxc/lib/libdxcompiler.so* "$dxc/lib/$ARCH/"
  configure app/thirdparty/reblue-XenosRecomp "$OUT/xenos_recomp/build" -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++ -DXENOS_RECOMP_RENUT=ON -DXENOS_RECOMP_DXIL=OFF "-DCMAKE_BUILD_RPATH=$ROOT/$dxc/lib/$ARCH"
  cmake --build "$OUT/xenos_recomp/build" --target XenosRecomp -j "$JOBS"
  configure app/thirdparty/uam out/deko3d_tools/uam-build -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  ninja -C out/deko3d_tools/uam-build -j "$JOBS" uam_tool
  mkdir -p out/deko3d_tools/spirv-cross-build
  cp /usr/local/bin/spirv-cross out/deko3d_tools/spirv-cross-build/spirv-cross
  mkdir -p "$OUT/bin"
  local s=sdk/thirdparty m=sdk/thirdparty/libmspack/libmspack/mspack
  clang -O2 -c app/src/gtav/xmem_lzx.c -I"$m" -Iapp/src/gtav -o "$OUT/bin/xmem_lzx.o"
  clang -O2 -c "$s/crypto/rijndael-alg-fst.c" -I"$s/crypto" -o "$OUT/bin/aes.o"
  clang++ -O2 -std=c++20 tools/gtav_shader_dump.cpp "$OUT/bin/xmem_lzx.o" "$OUT/bin/aes.o" \
    -Iapp/src/gtav -I"$s/crypto" -I"$s/xxHash" -o "$OUT/bin/gtav_shader_dump"
}

codegen_signature() {
  {
    "$PY" tools/codegen_signature.py --parts
    sha256sum app/assets/default.xex app/assets/default.xexp "$1" app/renut_manifest.toml app/renut_config.toml
  } | signature
}

codegen() {
  local rexglue sig
  rexglue="$(ls "$ROOT"/sdk/out/linux-*/rexglue | head -n 1)"
  sig="$(codegen_signature "$rexglue")"
  if [ -f app/generated/codegen.build.stamp ] && unchanged codegen "$sig"; then
    return 0
  fi
  (cd app && REXGLUE_DUMP_IMAGE="$ROOT/out/renut_image.bin" "$rexglue" codegen renut_manifest.toml)
  POST_CODEGEN_JOBS="${POST_CODEGEN_JOBS:-$JOBS}" REXSDK_DIR="$ROOT/sdk" REXGLUE="$rexglue" "$PY" tools/post_codegen.py
  "$PY" tools/codegen_keep_mtimes.py app/generated
  touch app/generated/codegen.build.stamp
  echo "$sig" > "$OUT/codegen.sig"
}

shaders() {
  local sig programs
  programs=("$OUT/xenos_recomp/build/XenosRecomp/XenosRecomp" "$OUT/bin/gtav_shader_dump" /opt/dxc/lib/libdxcompiler.so
    out/deko3d_tools/uam-build/uam out/deko3d_tools/spirv-cross-build/spirv-cross)
  sig="$(signature "${programs[@]}" app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h tools/*.py tools/*.txt \
    tools/mac/switch_shaders.sh out/renut_image.bin "$DATA/game/common.rpf" "$DATA/update/update.rpf")"
  if unchanged shaders "$sig"; then
    return 0
  fi
  rm -rf out/renut_shader_dump
  mkdir -p out/renut_shader_dump "$OUT/shader-cache"
  "$OUT/bin/gtav_shader_dump" out/renut_image.bin out/renut_shader_dump "$DATA/game/common.rpf" "$DATA/update/update.rpf"
  BANJO_SHADER_CACHE="$OUT/shader-cache" BANJO_DXC_CACHE="$OUT/shader-cache/dxc" \
    BANJO_DXC_CACHE_ID="$(signature "${programs[@]}" | cut -c1-32)" \
    SHADER_CACHE=0 SHADERS=1 BUILD_DIR="$OUT" PYTHON="$PY" bash tools/mac/switch_shaders.sh
  echo "$sig" > "$OUT/shaders.sig"
}

nro() {
  local build="$NRO_BUILD" name=gtav-nx.nro link=4
  [ "$PGO" != generate ] || name=gtav-nx-pgo-train.nro
  [ "$JOBS" -ge 4 ] || link="$JOBS"
  drop_old_objects "$build"
  configure app "$build" \
    -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/switch/cmake/switch-devkitA64.cmake" -DDEVKITPRO=/opt/devkitpro \
    -DREXSDK_DIR="$ROOT/sdk" -DPYTHON_EXECUTABLE="$PY" -DPython3_EXECUTABLE="$PY" \
    -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator \
    -DBANJO_DEKO3D_SPIRV_CROSS="$ROOT/out/deko3d_tools/spirv-cross-build/spirv-cross" \
    -DBANJO_DEKO3D_UAM="$ROOT/out/deko3d_tools/uam-build/uam" \
    $(cat tools/mac/switch_release.args) -DBANJO_SWITCH_LTO_JOBS="$link" -DBANJO_PGO="$PGO"
  cmake --build "$build" -j "$JOBS"
  mkdir -p "$SD"
  cp "$build/renut.nro" "$SD/$name"
}

cache() {
  local sig
  sig="$(signature "$OUT/shaders.sig" tools/*.py tools/gtav_shader_cache.sh shaders/gtav/* \
    "$NRO_BUILD"/renut_gpu/host_shaders/*.deko3d.h out/deko3d_tools/uam-build/uam)"
  if [ -f "$SD/deko3d_shaders.bin" ] && [ -f "$SD/deko3d_shaders.bin.idx" ] && unchanged cache "$sig"; then
    return 0
  fi
  BUILD_DIR="$ROOT/$NRO_BUILD" PYTHON="$PY" bash tools/gtav_shader_cache.sh "$SD"
  echo "$sig" > "$OUT/cache.sig"
}

pack() {
  bash tools/gtav_repack.sh "$DATA" "$PACKED"
}

case "${1:-}" in
  --step)
    "$2"
    ;;
  sd)
    CARD=/out/sd/switch/gtav-nx
    PACKED="$CARD/data"
    LOGS=/out/logs
    if [ -d "$DATA/game" ]; then
      run_steps tools codegen shaders nro cache pack
    else
      DATA="$ROOT/out/game"
      run_steps unpack tools codegen shaders nro cache pack
    fi
    cp "$SD/gtav-nx.nro" "$SD/deko3d_shaders.bin" "$SD/deko3d_shaders.bin.idx" "$CARD/"
    chown -R --reference=/out /out/sd /out/logs
    ;;
  forwarder)
    [ -f /keys/prod.keys ] || { echo "mount the folder with your console's prod.keys at /keys" >&2; exit 1; }
    [ -f "$SD/gtav-nx.nro" ] || { echo "build the NRO first" >&2; exit 1; }
    IN_BUILD_IMAGE=1 PYTHON="$PY" bash tools/mac/build_forwarder.sh --keys /keys/prod.keys \
      --nro "$SD/gtav-nx.nro" --output out/sd/gtav-nx.nsp "${@:2}"
    echo "NSP: out/sd/gtav-nx.nsp"
    ;;
  repack)
    [ -d /out ] || { echo "mount an empty folder for the packed game at /out" >&2; exit 1; }
    [ -f out/renut_image.bin ] || { echo "build the NRO first" >&2; exit 1; }
    pack
    ;;
  *)
    "$PY" tools/check_game_data.py "$DATA"
    run_steps tools codegen shaders nro cache
    echo "Ready: $(ls -d "$SD"/* | tr '\n' ' ')"
    ;;
esac

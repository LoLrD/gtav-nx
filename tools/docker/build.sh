#!/usr/bin/env bash
set -euo pipefail

ROOT=/gtav-nx
DATA="${DATA:-/data}"
JOBS="${JOBS:-$(nproc)}"
OUT="$ROOT/out/docker"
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

LOGS="$OUT/logs"
mkdir -p "$LOGS"
cd "$ROOT"

step() {
  local name="$1" start=$SECONDS
  echo "== $name"
  if ! bash "$0" --step "$2" > "$LOGS/$name.log" 2>&1; then
    tail -n 30 "$LOGS/$name.log" >&2
    echo "$name failed: out/docker/logs/$name.log" >&2
    exit 1
  fi
  echo "   done in $(( (SECONDS - start + 30) / 60 )) min"
}

need() {
  [ -f "$DATA/$1" ] || { echo "missing $1 in the game folder: see docs/building-gtav.md" >&2; exit 1; }
}

assets() {
  if [ ! -f app/assets/default.xex ]; then
    mkdir -p app/assets
    cp "$DATA/game/default.xex" "$DATA/game/default.xexp" app/assets/
  fi
}

host_tools() {
  if [ ! -f "$OUT/host/CMakeCache.txt" ]; then
    cmake -S sdk -B "$OUT/host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
  fi
  cmake --build "$OUT/host" --target rexglue -j "$JOBS"
  local dxc=app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin
  mkdir -p "$dxc/bin/$ARCH" "$dxc/lib/$ARCH"
  cp /opt/dxc/bin/dxc-linux "$dxc/bin/$ARCH/"
  cp -P /opt/dxc/lib/libdxcompiler.so* "$dxc/lib/$ARCH/"
  if [ ! -f "$OUT/xenos_recomp/build/CMakeCache.txt" ]; then
    cmake -S app/thirdparty/reblue-XenosRecomp -B "$OUT/xenos_recomp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DXENOS_RECOMP_RENUT=ON -DXENOS_RECOMP_DXIL=OFF \
      "-DCMAKE_BUILD_RPATH=$ROOT/$dxc/lib/$ARCH"
  fi
  cmake --build "$OUT/xenos_recomp/build" --target XenosRecomp -j "$JOBS"
  if [ ! -f out/deko3d_tools/uam-build/CMakeCache.txt ]; then
    cmake -S app/thirdparty/uam -B out/deko3d_tools/uam-build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_POLICY_VERSION_MINIMUM=3.5
  fi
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
  } | sha256sum | cut -c1-64
}

codegen() {
  local rexglue sig
  rexglue="$(ls "$ROOT"/sdk/out/linux-*/rexglue | head -n 1)"
  sig="$(codegen_signature "$rexglue")"
  if [ -f app/generated/codegen.build.stamp ] && [ "$(cat "$OUT/codegen.sig" 2> /dev/null)" = "$sig" ]; then
    echo "the generated code is up to date"
    return 0
  fi
  (cd app && REXGLUE_DUMP_IMAGE="$ROOT/out/renut_image.bin" "$rexglue" codegen renut_manifest.toml)
  POST_CODEGEN_JOBS="${POST_CODEGEN_JOBS:-$JOBS}" REXSDK_DIR="$ROOT/sdk" REXGLUE="$rexglue" "$PY" tools/post_codegen.py
  "$PY" tools/codegen_keep_mtimes.py app/generated
  touch app/generated/codegen.build.stamp
  echo "$sig" > "$OUT/codegen.sig"
}

shaders() {
  rm -rf out/renut_shader_dump
  mkdir -p out/renut_shader_dump
  "$OUT/bin/gtav_shader_dump" out/renut_image.bin out/renut_shader_dump "$DATA/game/common.rpf" "$DATA/update/update.rpf"
  SHADER_CACHE=0 BUILD_DIR="$OUT" PYTHON="$PY" bash tools/mac/switch_shaders.sh
}

cache() {
  BUILD_DIR="$ROOT/$NRO_BUILD" PYTHON="$PY" bash tools/gtav_shader_cache.sh out/sd/switch/gtav-nx
}

nro() {
  local build="$NRO_BUILD" name=gtav-nx.nro
  [ "$PGO" != generate ] || name=gtav-nx-pgo-train.nro
  if [ ! -f "$build/CMakeCache.txt" ]; then
    cmake -S app -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$ROOT/tools/switch/cmake/switch-devkitA64.cmake" -DDEVKITPRO=/opt/devkitpro \
      -DREXSDK_DIR="$ROOT/sdk" -DPYTHON_EXECUTABLE="$PY" -DPython3_EXECUTABLE="$PY" \
      -DBANJO_GLSLANG_VALIDATOR=/usr/bin/glslangValidator \
      -DBANJO_DEKO3D_SPIRV_CROSS="$ROOT/out/deko3d_tools/spirv-cross-build/spirv-cross" \
      -DBANJO_DEKO3D_UAM="$ROOT/out/deko3d_tools/uam-build/uam" \
      $(cat tools/mac/switch_release.args) -DBANJO_PGO="$PGO"
  fi
  cmake --build "$build" -j "$JOBS"
  mkdir -p out/sd/switch/gtav-nx
  cp "$build/renut.nro" "out/sd/switch/gtav-nx/$name"
}

if [ "${1:-}" = --step ]; then
  "$2"
  exit 0
fi

if [ "${1:-}" = forwarder ]; then
  [ -f /keys/prod.keys ] || { echo "mount the folder with your console's prod.keys at /keys" >&2; exit 1; }
  [ -f out/sd/switch/gtav-nx/gtav-nx.nro ] || { echo "build the NRO first" >&2; exit 1; }
  IN_BUILD_IMAGE=1 PYTHON="$PY" bash tools/mac/build_forwarder.sh --keys /keys/prod.keys \
    --nro out/sd/switch/gtav-nx/gtav-nx.nro --output out/sd/gtav-nx.nsp "${@:2}"
  echo "NSP: out/sd/gtav-nx.nsp"
  exit 0
fi

if [ "${1:-}" = repack ]; then
  [ -d /out ] || { echo "mount an empty folder for the packed game at /out" >&2; exit 1; }
  [ -f out/renut_image.bin ] || { echo "build the NRO first" >&2; exit 1; }
  JOBS="$JOBS" bash tools/gtav_repack.sh "$DATA" /out/gtav-data
  exit 0
fi

need game/default.xex
need game/default.xexp
need game/common.rpf
need update/update.rpf

step assets assets
step tools host_tools
step codegen codegen
step shaders shaders
step nro nro
step cache cache
echo "NRO: $(ls out/sd/switch/gtav-nx/*.nro | tr '\n' ' ')"

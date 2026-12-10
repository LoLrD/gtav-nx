#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "switch_shaders $(basename "$ROOT")"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
PY="${PYTHON:-$ROOT/out/venv/bin/python}"
EXE="$BUILD/xenos_recomp/build/XenosRecomp/XenosRecomp"
COMMON="$ROOT/app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h"
DUMP="$ROOT/out/renut_shader_dump"
WORK="$ROOT/out/deko3d_shaders"
PKG="app/out/renut_switch"
EARLY="$WORK/early_alpha_hlsl"
SPIRV="$WORK/spirv"

[ -x "$EXE" ] || { echo "no $EXE: build the Mac app with Renut first" >&2; exit 1; }
if [ "${SHADER_CACHE:-1}" != 0 ]; then
  export BANJO_SHADER_CACHE="${BANJO_SHADER_CACHE:-$(cd "$ROOT/.." && pwd)/shader-cache}"
  export BANJO_DXC_CACHE="$BANJO_SHADER_CACHE/dxc"
  BANJO_DXC_CACHE_ID="$(cat "$EXE" "$(otool -l "$EXE" | awk '/LC_RPATH/ {getline; getline; print $2; exit}')/libdxcompiler.dylib" \
    | shasum -a 256 | cut -c1-32)"
  export BANJO_DXC_CACHE_ID
  mkdir -p "$BANJO_SHADER_CACHE"
  find "$BANJO_SHADER_CACHE" -type f -mtime +14 -delete
fi
rm -rf "$EARLY" "$SPIRV"
mkdir -p "$EARLY" "$SPIRV"
unset BANJO_CENTROID
GTAV_HLSL_DUMP_VERTEX=1 BANJO_HLSL_DUMP_ONLY=1 "$EXE" "$DUMP" "$WORK/early_alpha_pass1.cpp" "$COMMON" "$EARLY"
"$PY" "$ROOT/tools/renut_early_alpha.py" "$EARLY"
"$PY" "$ROOT/tools/pgr3_no_fallthrough.py" "$EARLY" --hash-file "$ROOT/tools/pgr3_no_fallthrough_hashes.txt"
[ "${GTAV_TILE_PENUMBRA_ALL:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_tile_penumbra_all.py" "$EARLY"
[ "${GTAV_TILE_SKY_ALL:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_tile_sky_all.py" "$EARLY"
"$PY" "$ROOT/tools/gtav_light_sprite_min_px.py" "$EARLY"
[ "${GTAV_SSAO_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_ssao_host_px.py" "$EARLY"
[ "${GTAV_PRECIP_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_precip_min_px.py" "$EARLY"
[ "${GTAV_CABLE_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_cable_min_px.py" "$EARLY"
[ "${GTAV_SKIN_NOISE_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_skin_noise_host.py" "$EARLY"
"$PY" "$ROOT/tools/gtav_checker_pos.py" "$EARLY"
[ "${GTAV_SHADOW_DITHER_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_shadow_blur_host.py" "$EARLY"
[ "${GTAV_SHADOW_DITHER_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_shadow_dither_pos.py" "$EARLY"
[ "${GTAV_FXAA_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_fxaa_host_px.py" "$EARLY"
[ "${GTAV_DEPTH_DOWN_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_depth_down_host.py" "$EARLY"
[ "${GTAV_BILINEAR_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_bilinear_host.py" "$EARLY"
[ "${GTAV_LIGHT_RAYS_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_light_rays_dither_pos.py" "$EARLY"
[ "${GTAV_GOLF_TRAIL_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_golf_trail_min_px.py" "$EARLY"
[ "${GTAV_TEXEL_LITERALS_HOST:-1}" = 0 ] || "$PY" "$ROOT/tools/gtav_texel_literals_host.py" "$EARLY"
BANJO_HLSL_OVERRIDE="$EARLY" BANJO_DEKO3D_SPIRV_DIR="$SPIRV" "$EXE" "$DUMP" "$WORK/shader_cache_deko3d.cpp" "$COMMON"
cd "$ROOT"
"$PY" tools/deko3d_shaders.py --spirv "$SPIRV" --out "$WORK"
"$PY" tools/deko3d_glsl_opt.py --in "$WORK/glsl" --out "$WORK/glsl_opt"
"$PY" tools/deko3d_shader_package.py --glsl "$WORK/glsl_opt" --out "$PKG"
mkdir -p "$WORK/pc/renut_gpu"
cp "$WORK/shader_cache_deko3d.cpp" "$WORK/pc/renut_gpu/shader_cache.cpp"
"$PY" tools/renut_switch_shader_cache.py --pc "$WORK/pc"
ls -la "$PKG"

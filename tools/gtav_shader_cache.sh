#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
PY="${PYTHON:-python3}"
OUT="${1:-$ROOT/out/sd/switch/gtav-nx}"
WORK="$ROOT/out/deko3d_shaders"
LISTS="$ROOT/shaders/gtav"
TMP="$ROOT/out/shader_cache_build"
HOST="${BUILD_DIR:-$ROOT/app/out/mac}/renut_gpu/host_shaders"

[ -f "$WORK/shader_cache_deko3d.cpp" ] && [ -d "$WORK/glsl_opt" ] || {
  echo "no translated shaders in $WORK: run the shader step (tools/mac/switch_shaders.sh) first" >&2
  exit 1
}
[ -d "$HOST" ] || { echo "no host shaders in $HOST: build the Mac app first" >&2; exit 1; }
mkdir -p "$OUT" "$TMP"
cd "$ROOT"
lists=()
samples=()
for list in "$LISTS"/*.bin; do
  lists+=(--list "$list")
  samples+=(--sample "$list")
done
variants=("${lists[@]}" --predicted "$TMP/predicted.txt" --predicted-min-score 0 --shipped-only --generic
  --vertex-layouts "$LISTS/vertex_layouts.txt" --code-effects "$LISTS/code_effects.txt" --passes "$LISTS/effect_passes.txt"
  --code-copy 4:6 --res-copies --res-odd-heights --prune --host-shaders "$HOST"
  --console-check "$ROOT/tools/gtav_console_variants.txt" --jobs "${JOBS:-6}")
"$PY" tools/deko3d_variant_predict.py "${samples[@]}" --table "$WORK/shader_cache_deko3d.cpp" --glsl "$WORK/glsl_opt" \
  --passes "$LISTS/effect_passes.txt" --out "$TMP/predicted.txt"
reuse=()
[ -f "$OUT/deko3d_shaders.bin" ] && reuse=(--merge "$OUT/deko3d_shaders.bin")
[ -f "$TMP/plain.bin" ] && reuse+=(--merge "$TMP/plain.bin")
"$PY" tools/deko3d_variant_cache.py "${variants[@]}" --glsl "$WORK/glsl_opt" ${reuse[@]+"${reuse[@]}"} --checkpoint "$TMP/checkpoint.bin" --out "$TMP/plain.bin"
"$PY" tools/deko3d_dksh_dict.py "$TMP/plain.bin" "$TMP/deko3d_shaders.dict"
"$PY" tools/deko3d_variant_cache.py "${variants[@]}" --glsl "$WORK/glsl_opt" --merge "$TMP/plain.bin" \
  --dksh-dict "$TMP/deko3d_shaders.dict" --out "$OUT/deko3d_shaders.bin"
rm -rf "$TMP"
ls -la "$OUT/deko3d_shaders.bin"

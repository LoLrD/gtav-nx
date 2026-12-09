#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
CACHE="$(cd "$ROOT/.." && pwd)/ccache"

command -v ccache > /dev/null || { echo "no ccache: brew install ccache" >&2; exit 1; }
if grep -q "^CMAKE_CXX_COMPILER_LAUNCHER.*ccache" "$BUILD/CMakeCache.txt" 2> /dev/null; then
  echo "$BUILD already builds through ccache" >&2
  exit 1
fi
[ -f "$ROOT/app/generated/rexglue.cmake" ] || { echo "no generated tree in $ROOT/app/generated" >&2; exit 1; }
if ! grep -q "post_codegen.stamp" "$ROOT/tools/post_codegen.py"; then
  rm -f "$ROOT/app/generated/codegen.stamp" "$ROOT/app/generated/codegen.build.stamp"
fi

started=$SECONDS
rm -rf "$BUILD" "$ROOT/out/host"
before="$(CCACHE_DIR="$CACHE" ccache --print-stats | awk '$1 == "direct_cache_hit" || $1 == "preprocessed_cache_hit" {h += $2} $1 == "cache_miss" {m = $2} END {print h + 0, m + 0}')"
"$ROOT/tools/mac/build_host.sh"
"$ROOT/tools/mac/build_app.sh" "$@"
after="$(CCACHE_DIR="$CACHE" ccache --print-stats | awk '$1 == "direct_cache_hit" || $1 == "preprocessed_cache_hit" {h += $2} $1 == "cache_miss" {m = $2} END {print h + 0, m + 0}')"
read -r h0 m0 <<< "$before"
read -r h1 m1 <<< "$after"
echo "ccache: $((h1 - h0)) hits, $((m1 - m0)) misses; $(( (SECONDS - started + 30) / 60 )) min"

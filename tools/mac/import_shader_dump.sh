#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="$1"
DST="$ROOT/out/renut_shader_dump"

mkdir -p "$DST"
for f in "$SRC"/[vp]s_*.bin; do
  cp "$f" "$DST/$(basename "$f" | tr 'A-F' 'a-f')"
done
ls "$DST" | wc -l

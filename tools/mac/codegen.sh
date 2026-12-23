#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "codegen $(basename "$ROOT")"
REXGLUE="${REXGLUE:-$ROOT/sdk/out/mac-arm64/rexglue}"
LOG="${LOG:-$ROOT/out/codegen.log}"

export REXGLUE_DUMP_IMAGE="$ROOT/out/renut_image.bin"
mkdir -p "$ROOT/out"
cd "$ROOT/app"
python3 "$ROOT/tools/code_files.py" --restore
"$REXGLUE" codegen "$ROOT/app/renut_manifest.toml" > "$LOG" 2>&1 && code=0 || code=$?
tail -n 4 "$LOG"
exit "$code"

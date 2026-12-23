#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/build.lock}" HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$HOME/work/gtav/build.queue}"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "codegen_audit $(basename "$ROOT")"
export CODEGEN_CACHE="${CODEGEN_CACHE-$(cd "$ROOT/.." && pwd)/codegen-cache}" REXSDK_DIR="$ROOT/sdk"
export POST_CODEGEN_JOBS="${POST_CODEGEN_JOBS:-$(sysctl -n hw.ncpu)}"
"$ROOT/out/venv/bin/python" "$ROOT/tools/codegen_cache.py" --audit "$@"

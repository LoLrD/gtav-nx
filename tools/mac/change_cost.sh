#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export CODEGEN_CACHE="${CODEGEN_CACHE-$(cd "$ROOT/.." && pwd)/codegen-cache}"
exec "$ROOT/out/venv/bin/python" "$ROOT/tools/change_cost.py" "$@"

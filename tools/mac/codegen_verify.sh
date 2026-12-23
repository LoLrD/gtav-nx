#!/usr/bin/env bash
set -euo pipefail

if [ "${1:-}" = -h ] || [ "${1:-}" = --help ]; then
  echo "usage: tools/mac/codegen_verify.sh [copy]" >&2
  echo "  generates the code of a copy (default: this one) again from nothing, without the cache, in a folder beside it," >&2
  echo "  and compares every file with the copy's app/generated. The copy is only read. About 10 minutes." >&2
  exit 2
fi
SELF="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
ROOT="$(cd "${1:-$SELF}" && pwd -P)"
export HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/build.lock}" HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$HOME/work/gtav/build.queue}"
source "$SELF/tools/mac/heavy_lock.sh"
UNLOCK=:
[ -n "${HEAVY_LOCK_HELD:-}" ] || UNLOCK=heavy_unlock
heavy_lock "codegen_verify $(basename "$ROOT")"
[ -f "$ROOT/app/generated/post_codegen.stamp" ] || { echo "$ROOT has no finished generated tree" >&2; exit 1; }

STAMP="$(shasum -a 256 < "$ROOT/app/generated/post_codegen.stamp")"
WORK="$ROOT-verify"
rm -rf "$WORK"
trap 'rm -rf "$WORK"; $UNLOCK' EXIT
mkdir -p "$WORK/app/generated" "$WORK/sdk" "$WORK/out"
cp -c -pR "$ROOT/tools" "$WORK/tools"
for name in $(ls -A "$ROOT/app"); do
  case "$name" in
    out | generated) ;;
    assets | thirdparty) ln -s "$ROOT/app/$name" "$WORK/app/$name" ;;
    *) cp -c -pR "$ROOT/app/$name" "$WORK/app/$name" ;;
  esac
done
cp -c -pR "$ROOT/sdk/src" "$ROOT/sdk/include" "$WORK/sdk/"
cp -c -p "$ROOT/app/generated/codegen.partition.json" "$WORK/app/generated/"
[ ! -f "$ROOT/app/generated/rexglue.cmake" ] || cp -c -p "$ROOT/app/generated/rexglue.cmake" "$WORK/app/generated/"

PY="$ROOT/out/venv/bin/python"
env -u CODEGEN_CACHE REXSDK_DIR="$WORK/sdk" REXGLUE="${REXGLUE:-$ROOT/sdk/out/mac-arm64/rexglue}" \
  POST_CODEGEN_JOBS="${POST_CODEGEN_JOBS:-$(sysctl -n hw.ncpu)}" "$PY" "$WORK/tools/post_codegen.py" > "$ROOT/out/codegen_verify.log" 2>&1 || {
  tail -n 5 "$ROOT/out/codegen_verify.log" >&2
  echo "the full generation failed: $ROOT/out/codegen_verify.log" >&2
  exit 1
}
cat "$WORK/out/post_codegen_times.jsonl" >> "$ROOT/out/post_codegen_times.jsonl"
"$PY" "$ROOT/tools/codegen_cache.py" --compare "$ROOT/app/generated" "$WORK/app/generated"
[ "$STAMP" = "$(shasum -a 256 < "$ROOT/app/generated/post_codegen.stamp")" ] || { echo "the tree was generated again during the check: run it once more" >&2; exit 1; }
echo "$STAMP" > "$ROOT/out/codegen_verified.sum"

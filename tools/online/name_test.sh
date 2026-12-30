#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT:?}"' EXIT
clang++ -std=c++23 -O2 -g -Wall -Wextra ${SANITIZE:+-fsanitize="$SANITIZE"} -I"$ROOT/app/src/gtav/online" \
  "$ROOT/tools/online/name_test.cpp" -o "$OUT/name_test"
"$OUT/name_test"

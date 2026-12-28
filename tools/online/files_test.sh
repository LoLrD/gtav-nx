#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
ONLINE="$ROOT/app/src/gtav/online"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT:?}"' EXIT
clang++ -std=c++23 -O2 -g -Wall -Wextra ${SANITIZE:+-fsanitize="$SANITIZE"} -DFMT_HEADER_ONLY -I"$ROOT/tools/online/stub" -I"$ROOT/sdk/include" \
  -I"$ROOT/sdk/thirdparty/fmt/include" -I"$ONLINE" "$ROOT/tools/online/files_test.cpp" "$ONLINE/online_copies.cpp" -o "$OUT/files_test"
mkdir "$OUT/saves"
"$OUT/files_test" "$OUT/saves"

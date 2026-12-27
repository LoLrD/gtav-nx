#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
NET="$ROOT/app/src/gtav/online/net"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT:?}"' EXIT
clang++ -std=c++23 -O2 -g -Wall -Wextra -pthread ${SANITIZE:+-fsanitize="$SANITIZE"} -I"$ROOT/tools/online/stub" -I"$ROOT/sdk/include" -I"$NET" \
  "$ROOT/tools/online/room_test.cpp" "$NET/seal.cpp" "$NET/room_wire.cpp" "$NET/router_port.cpp" "$NET/meeting.cpp" -o "$OUT/room_test"
"$OUT/room_test"

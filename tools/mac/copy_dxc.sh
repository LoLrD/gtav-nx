#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="$1"
DST="$ROOT/app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin"

mkdir -p "$DST/lib/arm64" "$DST/bin/arm64"
cp "$SRC/lib/arm64/libdxcompiler.dylib" "$DST/lib/arm64/"
cp "$SRC/bin/arm64/dxc-macos" "$DST/bin/arm64/"

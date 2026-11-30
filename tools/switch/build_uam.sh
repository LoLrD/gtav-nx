#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
IMAGE="${DEVKITA64_IMAGE:-gtav-nx-build}"
OUT="$ROOT/build/uam-renut"
REPO="https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base"
COMMIT="3c2c86b37f8d6c0002a89fa7938cd5eaf11cadbd"

if [ ! -d "$OUT/repo/.git" ]; then
  git clone -q --filter=blob:none --no-checkout --sparse "$REPO" "$OUT/repo"
  git -C "$OUT/repo" sparse-checkout set app/thirdparty/uam
fi
git -C "$OUT/repo" checkout -q "$COMMIT"
docker run --rm -v "$OUT:/u" -w /u "$IMAGE" sh -c \
  'cmake -S repo/app/thirdparty/uam -B b -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null && ninja -C b uam_tool >/dev/null'
echo "$OUT/b/uam"

#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
IMAGE="${DEVKITA64_IMAGE:-gtav-ultimate-build}"
NRO_PATH="${NRO_PATH:-sdmc:/switch/gtav-nx/gtav-nx.nro}"
HBLOADER_URL="https://github.com/switchbrew/nx-hbloader.git"
HBLOADER_COMMIT="82b95122c5ae8dc059bf23893ba7623c72c86773"
SRC="$ROOT/out/forwarder/nx-hbloader"

if [ -z "${IN_BUILD_IMAGE:-}" ]; then
  docker info > /dev/null 2>&1 || { echo "the Docker daemon is not running" >&2; exit 1; }
  docker image inspect "$IMAGE" > /dev/null 2>&1 || { echo "no Docker image $IMAGE: run tools/mac/build_switch.sh first" >&2; exit 1; }
fi

if [[ ! -d "$SRC/.git" ]]; then
  mkdir -p "$(dirname "$SRC")"
  git clone -q "$HBLOADER_URL" "$SRC"
fi
git -C "$SRC" checkout -q --force "$HBLOADER_COMMIT"

python3 -I - "$SRC/source/main.c" "$NRO_PATH" <<'PY'
import sys

path, nro = sys.argv[1], sys.argv[2]
text = open(path).read()
edits = [
    ('#define DEFAULT_NRO "sdmc:/hbmenu.nro"', f'#define DEFAULT_NRO "{nro}"'),
    ('static char g_nextNroPath[512];', 'static char g_nextNroPath[512];\nstatic bool g_forwarded;'),
    ("    if (g_nextNroPath[0] == '\\0')\n    {",
     "    if (g_forwarded && g_nextNroPath[0] == '\\0')\n        svcExitProcess();\n\n"
     "    if (g_nextNroPath[0] == '\\0')\n    {"),
    ('    nroEntrypointTrampoline(&entries[0], -1, g_nroAddr);',
     '    g_forwarded = true;\n    nroEntrypointTrampoline(&entries[0], -1, g_nroAddr);'),
]
for old, new in edits:
    if text.count(old) != 1:
        sys.exit(f"error: nx-hbloader {path} changed: {old!r} not found once")
    text = text.replace(old, new)
open(path, "w").write(text)
PY

if [ -n "${IN_BUILD_IMAGE:-}" ]; then
  make -C "$SRC" -j4 > /dev/null
else
  docker run --rm -v "$ROOT:$ROOT" -w "$SRC" "$IMAGE" make -j4 > /dev/null
fi
"${PYTHON:-python3}" "$ROOT/tools/switch/build_forwarder.py" --loader "$SRC/hbl.nso" "$@"

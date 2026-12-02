#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
NRO_PATH="${NRO_PATH:-sdmc:/switch/gtav-nx/gtav-nx.nro}"
HBLOADER_URL="https://github.com/switchbrew/nx-hbloader.git"
HBLOADER_COMMIT="82b95122c5ae8dc059bf23893ba7623c72c86773"
SRC="$ROOT/out/forwarder/nx-hbloader"

source "$ROOT/tools/switch/docker.sh"
ensure_image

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

docker run --rm -v "$ROOT:$ROOT" -w "$SRC" "$IMAGE" make -j4 >/dev/null
"${PYTHON:-python3}" "$ROOT/tools/switch/build_forwarder.py" --loader "$SRC/hbl.nso" "$@"

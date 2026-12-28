#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
OUT="$(mktemp -d)"
trap 'rm -rf "${OUT:?}"' EXIT
clang -O2 -Wall -Wextra -dynamiclib "$ROOT/tools/online/socket_check.c" -o "$OUT/socket_check.dylib"
ninja -C "$BUILD" -t compdb > "$OUT/compdb.json"
python3 - "$BUILD" "$OUT" "$ROOT/tools/online/select_test.cpp" <<'P'
import json
import shlex
import subprocess
import sys

build, out, source = sys.argv[1:]
entry = next(e for e in json.load(open(f"{out}/compdb.json")) if e["file"].endswith("/online/online_xnet.cpp"))
words, command = iter(shlex.split(entry["command"])), []
for word in words:
    if word in ("-o", "-c", "-MF", "-MT", "-MQ"):
        next(words)
    elif word not in ("-MD", "-MMD"):
        command.append(word)
command += ["-w", source, "-o", f"{out}/select_test", f"{build}/librexruntime.dylib", f"-Wl,-rpath,{build}"]
subprocess.run(command, cwd=entry["directory"], check=True)
P
mkdir -p "$OUT/root/data"
DYLD_INSERT_LIBRARIES="$OUT/socket_check.dylib" "$OUT/select_test" "$OUT/root/data" 2>&1 | grep -vE '^\[[0-9i]'
exit "${PIPESTATUS[0]}"

#!/usr/bin/env bash
set -euo pipefail

source "$(cd "$(dirname "$0")" && pwd)/common.sh"

MODE="${1:-dump}"
case "$MODE" in
  dump|--no-dump|--clean) ;;
  *) echo "usage: pgo_fetch.sh [--no-dump | --clean]" >&2; exit 2 ;;
esac
PGO_SD="$SD_DIR/pgo"
PGO_OUT="${PGO_OUT:-$ROOT/out/nx-pgo-use}"
WAIT_SECS="${PGO_WAIT_SECS:-900}"
BATCH=200

check_console

if [[ "$MODE" == "--clean" ]]; then
  files=()
  while IFS= read -r f; do [[ -n "$f" ]] && files+=("$f"); done < <(ftp_list "$PGO_SD")
  for ((i = 0; i < ${#files[@]}; i += BATCH)); do
    quotes=()
    for f in "${files[@]:i:BATCH}"; do quotes+=(-Q "*DELE $PGO_SD/$f"); done
    ftp_curl "$FTP_BASE" "${quotes[@]}" -o /dev/null
  done
  echo "ok: ${#files[@]} files removed from $PGO_SD"
  exit 0
fi

if [[ "$MODE" == "dump" ]]; then
  flag="$(mktemp)"
  ftp_put "$flag" "pgo/dump.flag"
  rm -f "$flag"
  echo "dump requested ($PGO_SD/dump.flag), waiting for the game (up to $WAIT_SECS s)"
  for ((t = 0; ; t += 5)); do
    listing="$(ftp_list "$PGO_SD")"
    grep -qxF dump.flag <<<"$listing" || break
    if ((t >= WAIT_SECS)); then
      ftp_del "$PGO_SD/dump.flag"
      echo "error: the game did not answer the dump request: is the PGO=GENERATE build running?" >&2
      exit 1
    fi
    sleep 5
  done
  echo "profile written after ${t} s"
fi

fetch_dir="$PGO_OUT/pgo.fetch"
rm -rf "$fetch_dir"
mkdir -p "$fetch_dir"
ftp_get "$PGO_SD/pgo.pack" "$fetch_dir.pack" || { echo "error: no pgo.pack in $PGO_SD" >&2; exit 1; }
got=$(python3 -I - "$fetch_dir.pack" "$fetch_dir" <<'EOF'
import os, struct, sys
data, out, at, count = open(sys.argv[1], 'rb').read(), sys.argv[2], 0, 0
while at < len(data):
    (size,) = struct.unpack_from('<I', data, at)
    name = data[at + 4:at + 4 + size].decode()
    at += 4 + size
    (size,) = struct.unpack_from('<I', data, at)
    if '/' in name or not name.endswith('.gcda') or at + 4 + size > len(data):
        sys.exit(f'error: bad entry {name!r} in the pack')
    open(os.path.join(out, name), 'wb').write(data[at + 4:at + 4 + size])
    at += 4 + size
    count += 1
print(count)
EOF
)
rm -f "$fetch_dir.pack"
((got > 0)) || { echo "error: the pack holds no .gcda files" >&2; exit 1; }
ftp_del "$PGO_SD/pgo.pack"

rm -rf "$PGO_OUT/pgo"
mv "$fetch_dir" "$PGO_OUT/pgo"
echo "ok: $got .gcda files ($(du -sh "$PGO_OUT/pgo" | cut -f1)) in $PGO_OUT/pgo"
for dir in "$PGO_OUT/CMakeFiles/gtav_recomp.dir" "$PGO_OUT/CMakeFiles/gtav.dir" "$PGO_OUT/plume" "$PGO_OUT/rexglue-sdk"; do
  if [[ -d "$dir" ]]; then
    find "$dir" \( -name '*.obj' -o -name '*.gch' \) -delete
    echo "objects built with the previous profile removed from ${dir#"$ROOT"/}"
  fi
done

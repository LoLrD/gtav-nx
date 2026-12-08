#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
CONSOLE_ENV="${CONSOLE_ENV:-$ROOT/tools/mac/console.env}"
[ -f "$CONSOLE_ENV" ] && source "$CONSOLE_ENV"
: "${SWITCH_IP:?SWITCH_IP is not set: write it to tools/mac/console.env}"
FTP_BASE="ftp://$SWITCH_IP:${FTP_PORT:-5000}"
SD_DIR="${SD_DIR:-/switch/gtav-nx}"
NRO="${NRO:-$ROOT/app/out/switch/renut.nro}"

ftp() { curl -sS --retry 3 --retry-delay 3 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$@"; }
put() { ftp --ftp-create-dirs -T "$1" "$FTP_BASE$SD_DIR/$2"; }
names() { ftp "$FTP_BASE$SD_DIR/${1:+$1/}" -l | tr -d '\r' | sed 's#.*/##'; }
rename() {
  curl -sS --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$FTP_BASE$SD_DIR/" -Q "RNFR $SD_DIR/$1" -Q "RNTO $SD_DIR/$2" -l -o /dev/null || true
  names | grep -qx "$2" || { echo "rename of $1 to $2 failed" >&2; exit 1; }
}
player_config() {
  local tmp="$ROOT/out/console_toml"
  mkdir -p "$tmp"
  rm -f "$tmp/player.toml"
  names | grep -qx gtav.toml && ftp "$FTP_BASE$SD_DIR/gtav.toml" -o "$tmp/player.toml"
  python3 "$ROOT/tools/mac/toml_overlay.py" "$tmp/player.toml" "$ROOT/tools/mac/console/gtav.toml" "$tmp/gtav.toml"
  for set in ${AB:-}; do
    mv "$tmp/gtav.toml" "$tmp/bench.toml"
    python3 "$ROOT/tools/mac/toml_overlay.py" "$tmp/bench.toml" "$ROOT/tools/mac/console/ab/$set.toml" "$tmp/gtav.toml"
    echo "A/B set $set on top of the test keys"
  done
  put "$tmp/gtav.toml" gtav.toml
}
check() {
  ftp --max-time 30 "$FTP_BASE/" -l > /dev/null \
    || { echo "no connection to $SWITCH_IP (console off, other IP, or sys-ftpd not running)" >&2; exit 1; }
}
nro_tag() { grep -a -o -m1 -E 'uam[0-9]+-sw[0-9]+-bnx[0-9]+' "$NRO" | head -1 || true; }
tool_tag() { sed -n -E "s/^TAG = b'([^\\\\']+).*/\1/p" "$ROOT/tools/deko3d_variant_cache.py"; }
shader_cache() {
  local cache="$ROOT/out/deko3d_shaders" previous=()
  rm -f "$cache/console.bin"
  if names | grep -qx deko3d_shaders.bin; then
    ftp --max-time 600 "$FTP_BASE$SD_DIR/deko3d_shaders.bin" -o "$cache/console.bin"
  fi
  [ -f "$cache/deko3d_shaders.bin" ] && previous=(--merge "$cache/deko3d_shaders.bin")
  python3 "$ROOT/tools/deko3d_variant_cache.py" --list "$ROOT/app/out/mac/pipeline_list.bin" --shipped-only \
    --res-copies --res-odd-heights --generic --merge "$cache/console.bin" ${previous[@]+"${previous[@]}"} \
    --out "$cache/deko3d_shaders.new.bin"
  mv "$cache/deko3d_shaders.new.bin" "$cache/deko3d_shaders.bin"
  put "$cache/deko3d_shaders.bin" deko3d_shaders.bin
  if names | grep -qx deko3d_shaders.bin.idx; then
    ftp "$FTP_BASE/" -Q "DELE $SD_DIR/deko3d_shaders.bin.idx" -o /dev/null
  fi
  rm -f "$cache/console.bin"
}
record_deploy() {
  mkdir -p "$ROOT/out/console_runs"
  echo "$(date '+%Y-%m-%d %H:%M') $1: $(stat -f%z "$NRO") bytes, md5 $(md5 -q "$NRO"), built $(stat -f '%Sm' -t '%Y-%m-%d %H:%M' "$NRO"), shaders $2, AB ${AB:-none}, checks $CHECKS" \
    >> "$ROOT/out/console_runs/deploys.log"
}

case "${1:-}" in
  deploy)
    : "${CHECKS:?CHECKS is not set: the file with what the player checks in this run}"
    [ -s "$CHECKS" ] || { echo "$CHECKS is missing or empty" >&2; exit 1; }
    tag="$(nro_tag)"
    [ -n "$tag" ] && [ "$tag" = "$(tool_tag)" ] \
      || { echo "the NRO's shader compiler is '$tag', tools/deko3d_variant_cache.py makes '$(tool_tag)'" >&2; exit 1; }
    check
    target=gtav-ultimate.nro
    if names | grep -qx gtav-nx-old.nro; then target=gtav-nx.nro; fi
    put "$NRO" "$target"
    player_config
    put "$ROOT/tools/mac/console/bench.txt" renut_bench.txt
    shader_cache
    record_deploy "$target" "$tag"
    echo "uploaded to $SD_DIR: $target, gtav.toml with the test keys, renut_bench.txt, deko3d_shaders.bin ($tag)"
    echo
    echo "what to check in this run ($CHECKS):"
    cat "$CHECKS"
    ;;
  config)
    check
    player_config
    put "${2:-$ROOT/tools/mac/console/bench.txt}" renut_bench.txt
    echo "uploaded to $SD_DIR: gtav.toml with the test keys, renut_bench.txt from ${2:-bench.txt}"
    ;;
  swap)
    check
    names | grep -qx gtav-nx-old.nro && { echo "already swapped: gtav-nx-old.nro is there" >&2; exit 1; }
    rename gtav-nx.nro gtav-nx-old.nro
    rename gtav-ultimate.nro gtav-nx.nro
    echo "the forwarder now starts Renut; the old port is gtav-nx-old.nro"
    ;;
  restore)
    check
    names | grep -qx gtav-nx-old.nro || { echo "not swapped: no gtav-nx-old.nro" >&2; exit 1; }
    rename gtav-nx.nro gtav-ultimate.nro
    rename gtav-nx-old.nro gtav-nx.nro
    echo "the forwarder starts the old port again"
    ;;
  shaders)
    check
    shader_cache
    echo "uploaded to $SD_DIR: deko3d_shaders.bin (the console's own variants, the last upload's and the Mac list's)"
    ;;
  sampler)
    check
    flag=logs/rex/stacks_profile.flag
    if [ "${2:-}" = on ]; then
      put /dev/null "$flag"
    elif names logs/rex | grep -qx stacks_profile.flag; then
      ftp "$FTP_BASE/" -Q "DELE $SD_DIR/$flag" -o /dev/null
    fi
    echo "stack sampling ${2:-off} at the next start"
    ;;
  collect)
    NAME="${2:?usage: console.sh collect NAME}"
    RUN="$ROOT/out/console_runs/$NAME"
    check
    mkdir -p "$RUN"
    ftp --max-time 300 "$FTP_BASE$SD_DIR/logs/gtav.log" -o "$RUN/renut.log"
    ftp "$FTP_BASE/" -Q "DELE $SD_DIR/logs/gtav.log" -o /dev/null
    ftp --max-time 300 "$FTP_BASE$SD_DIR/logs/rex/rex_profile.log" -o "$RUN/rex_profile.log"
    for diag in $(names logs | grep '^frame_diag_'); do
      ftp --max-time 300 "$FTP_BASE$SD_DIR/logs/$diag" -o "$RUN/$diag"
      ftp "$FTP_BASE/" -Q "DELE $SD_DIR/logs/$diag" -o /dev/null
    done
    for dir in /atmosphere/crash_reports /atmosphere/fatal_reports; do
      ftp "$FTP_BASE$dir/" -l 2> /dev/null | tr -d '\r' | sed 's#.*/##' | grep -v '^\.*$' | sort > "$RUN/${dir##*/}.txt" || true
    done
    python3 "$ROOT/tools/mac/bench_windows.py" "$RUN/renut.log"
    ;;
  *)
    echo "usage: CHECKS=FILE console.sh deploy | config [SCRIPT] | shaders | swap | restore | sampler [on] | collect NAME" >&2
    exit 1
    ;;
esac

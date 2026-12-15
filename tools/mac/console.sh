#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
CONSOLE_ENV="${CONSOLE_ENV:-$ROOT/tools/mac/console.env}"
[ -f "$CONSOLE_ENV" ] && source "$CONSOLE_ENV"
: "${SWITCH_IP:?SWITCH_IP is not set: write it to tools/mac/console.env}"
FTP_BASE="ftp://$SWITCH_IP:${FTP_PORT:-5000}"
SD_DIR="${SD_DIR:-/switch/gtav-nx}"
NRO="${NRO:-$ROOT/app/out/switch/renut.nro}"
TOML="$ROOT/out/console_toml"
CACHE="$ROOT/out/deko3d_shaders"

MODE=()
[ "${FTP_ACTIVE:-0}" = 1 ] && MODE=(--ftp-port -)
UPLOADED="$ROOT/out/console_runs/uploaded.txt"
ftp() { curl -sS ${MODE[@]+"${MODE[@]}"} --retry 3 --retry-delay 3 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$@"; }
batch() {
  local args=(--fail-early) part=() a
  for a in "$@" ::; do
    if [ "$a" != :: ]; then
      part+=("$a")
      continue
    fi
    [ ${#part[@]} -gt 0 ] || continue
    if [ ${#args[@]} -gt 1 ]; then args+=(--next); fi
    args+=(${MODE[@]+"${MODE[@]}"} --retry 3 --retry-delay 3 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "${part[@]}")
    part=()
  done
  if [ ${#args[@]} -gt 1 ]; then curl -sS "${args[@]}"; fi
}
put() { ftp --ftp-create-dirs -T "$1" "$FTP_BASE$SD_DIR/$2"; }
names() { ftp --max-time 30 "$FTP_BASE$SD_DIR/${1:+$1/}" -l | tr -d '\r' | sed 's#.*/##'; }
listing() {
  mkdir -p "$TOML"
  ftp --max-time 30 "$FTP_BASE$SD_DIR/${1:+$1/}" | tr -d '\r' > "$TOML/sizes.raw" \
    || { echo "no connection to $SWITCH_IP (console off, other IP, or sys-ftpd not running)" >&2; exit 1; }
  awk 'NF >= 9 { print $NF }' "$TOML/sizes.raw" > "$TOML/names.txt"
  awk 'NF >= 9 { print $NF, $5 }' "$TOML/sizes.raw" > "$TOML/sizes.txt"
}
on_console() {
  local name="$1" file="$2"
  [ -f "$UPLOADED" ] || return 1
  grep -qx "$name $(stat -f%z "$file")" "$TOML/sizes.txt" && grep -qx "$name $(md5 -q "$file")" "$UPLOADED"
}
note_uploaded() {
  local name="$1" file="$2"
  mkdir -p "$(dirname "$UPLOADED")"
  { grep -v "^$name " "$UPLOADED" 2> /dev/null || true; echo "$name $(md5 -q "$file")"; } > "$UPLOADED.new"
  mv "$UPLOADED.new" "$UPLOADED"
}
listed() { grep -qx "$1" "$TOML/names.txt"; }
harvest_recipes() {
  local file="$ROOT/shaders/gtav/runtime_variants.txt"
  { cat "$file" 2> /dev/null || true; grep -h -o 'run-time variant (.*' "$@" 2> /dev/null || true; } | sort -u > "$file.new"
  mv "$file.new" "$file"
}
rename() {
  curl -sS ${MODE[@]+"${MODE[@]}"} --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$FTP_BASE$SD_DIR/" -Q "RNFR $SD_DIR/$1" -Q "RNTO $SD_DIR/$2" -l -o /dev/null || true
  names | grep -qx "$2" || { echo "rename of $1 to $2 failed" >&2; exit 1; }
}
fetch_inputs() {
  local get=()
  rm -f "$TOML/player.toml" "$CACHE/console.bin"
  if listed gtav.toml; then get+=("$FTP_BASE$SD_DIR/gtav.toml" -o "$TOML/player.toml" ::); fi
  rm -f "$CACHE/console_list.new.bin"
  if [ "$1" = cache ] && listed pipeline_list.bin; then
    get+=(--max-time 600 "$FTP_BASE$SD_DIR/pipeline_list.bin" -o "$CACHE/console_list.new.bin" ::)
  fi
  batch ${get[@]+"${get[@]}"}
  if listed gtav.toml && [ ! -s "$TOML/player.toml" ]; then
    echo "gtav.toml on the console is empty: restore it first (the last one sent is $TOML/gtav.toml)" >&2
    exit 1
  fi
}
put_config() {
  local size
  put "$TOML/gtav.toml" gtav.toml.new
  size="$(ftp --max-time 30 "$FTP_BASE$SD_DIR/" | tr -d '\r' | awk '$NF == "gtav.toml.new" { print $5 }')"
  [ "$size" = "$(stat -f%z "$TOML/gtav.toml")" ] \
    || { echo "gtav.toml.new on the console is ${size:-missing}, gtav.toml there is untouched" >&2; exit 1; }
  if listed gtav.toml; then ftp "$FTP_BASE$SD_DIR/" -l -o /dev/null -Q "-DELE $SD_DIR/gtav.toml"; fi
  rename gtav.toml.new gtav.toml
}
build_config() {
  if [ -f "$TOML/player.toml" ]; then
    local ab_keys
    ab_keys="$(find "$ROOT/tools/mac/console/ab" -name '*.toml' ! -name play.toml -exec sed -n -E 's/^([a-z0-9_]+) *=.*/\1/p' {} + | sort -u | paste -s -d '|' -)"
    grep -v -E "^(banjo_renut_ab_[a-z_]*|gtav_native_ab_sweep_seconds|switch_profile_stacks|renut_steady_census|renut_fast_prefetches_late|[a-z0-9_]*_verify|${ab_keys}) =" "$TOML/player.toml" > "$TOML/player.clean.toml" || true
    mv "$TOML/player.clean.toml" "$TOML/player.toml"
  fi
  python3 "$ROOT/tools/mac/toml_overlay.py" "$TOML/player.toml" "$ROOT/tools/mac/console/gtav.toml" "$TOML/gtav.toml"
  for set in ${AB:-}; do
    mv "$TOML/gtav.toml" "$TOML/bench.toml"
    python3 "$ROOT/tools/mac/toml_overlay.py" "$TOML/bench.toml" "$ROOT/tools/mac/console/ab/$set.toml" "$TOML/gtav.toml"
    echo "A/B set $set on top of the test keys"
  done
}
build_cache() {
  heavy_lock "console cache $(basename "$ROOT")"
  [ -s "$CACHE/console_list.new.bin" ] && mv "$CACHE/console_list.new.bin" "$ROOT/shaders/gtav/pipeline_list_console.bin"
  harvest_recipes "$ROOT"/out/console_runs/*/renut.log
  PYTHON=python3 bash "$ROOT/tools/gtav_shader_cache.sh" "$CACHE"
}
cache_stale() {
  [ ! -s "$CACHE/deko3d_shaders.bin" ] && return 0
  [ -n "$(find "$ROOT/shaders/gtav" "$CACHE/shader_cache_deko3d.cpp" "$ROOT/tools/deko3d_variant_cache.py" \
    "$ROOT/tools/deko3d_variant_predict.py" "$ROOT/tools/gtav_shader_cache.sh" -type f \
    -newer "$CACHE/deko3d_shaders.bin" -print -quit)" ]
}
cache_part() {
  CACHE_PART=()
  on_console deko3d_shaders.bin "$CACHE/deko3d_shaders.bin" && return 0
  CACHE_PART=(-T "$CACHE/deko3d_shaders.bin" "$FTP_BASE$SD_DIR/deko3d_shaders.bin")
  if listed deko3d_shaders.bin.idx; then CACHE_PART+=(-Q "-DELE $SD_DIR/deko3d_shaders.bin.idx"); fi
}
nro_tag() { grep -a -o -m1 -E 'uam[0-9]+-sw[0-9]+-[a-z]+[0-9]+' "$NRO" | head -1 || true; }
tool_tag() { sed -n -E "s/^TAG = b'([^\\\\']+).*/\1/p" "$ROOT/tools/deko3d_variant_cache.py"; }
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
    listing
    target=gtav-ultimate.nro
    if listed gtav-nx-old.nro; then target=gtav-nx.nro; fi
    fetch_inputs config
    build_config
    if cache_stale; then build_cache; fi
    cache_part
    nro_part=(--ftp-create-dirs -T "$NRO" "$FTP_BASE$SD_DIR/$target" ::)
    on_console "$target" "$NRO" && nro_part=()
    put_config
    batch ${nro_part[@]+"${nro_part[@]}"} -T "$ROOT/tools/mac/console/bench.txt" "$FTP_BASE$SD_DIR/renut_bench.txt" :: \
      ${CACHE_PART[@]+"${CACHE_PART[@]}"}
    note_uploaded "$target" "$NRO"
    note_uploaded deko3d_shaders.bin "$CACHE/deko3d_shaders.bin"
    record_deploy "$target" "$tag"
    echo "uploaded to $SD_DIR: $([ ${#nro_part[@]} -gt 0 ] && echo "$target, " || echo "($target unchanged) ")gtav.toml with the test keys, renut_bench.txt, $([ ${#CACHE_PART[@]} -gt 0 ] && echo "deko3d_shaders.bin ($tag)" || echo "(deko3d_shaders.bin unchanged)")"
    echo
    echo "what to check in this run ($CHECKS):"
    cat "$CHECKS"
    ;;
  config)
    listing
    fetch_inputs config
    build_config
    put_config
    batch -T "${2:-$ROOT/tools/mac/console/bench.txt}" "$FTP_BASE$SD_DIR/renut_bench.txt"
    echo "uploaded to $SD_DIR: gtav.toml with the test keys, renut_bench.txt from ${2:-bench.txt}"
    ;;
  swap)
    listing
    listed gtav-nx-old.nro && { echo "already swapped: gtav-nx-old.nro is there" >&2; exit 1; }
    rename gtav-nx.nro gtav-nx-old.nro
    rename gtav-ultimate.nro gtav-nx.nro
    echo "the forwarder now starts Renut; the old port is gtav-nx-old.nro"
    ;;
  restore)
    listing
    listed gtav-nx-old.nro || { echo "not swapped: no gtav-nx-old.nro" >&2; exit 1; }
    rename gtav-nx.nro gtav-ultimate.nro
    rename gtav-nx-old.nro gtav-nx.nro
    echo "the forwarder starts the old port again"
    ;;
  cache)
    build_cache
    echo "built $CACHE/deko3d_shaders.bin: not uploaded"
    ;;
  shaders)
    listing
    fetch_inputs cache
    build_cache
    cache_part
    batch ${CACHE_PART[@]+"${CACHE_PART[@]}"}
    note_uploaded deko3d_shaders.bin "$CACHE/deko3d_shaders.bin"
    echo "deko3d_shaders.bin: $([ ${#CACHE_PART[@]} -gt 0 ] && echo uploaded || echo "unchanged, not uploaded")"
    ;;
  sampler)
    flag=logs/rex/stacks_profile.flag
    if [ "${2:-}" = on ]; then
      put /dev/null "$flag"
    else
      listing logs/rex
      if listed stacks_profile.flag; then
        batch "$FTP_BASE$SD_DIR/logs/rex/" -l -o /dev/null -Q "-DELE $SD_DIR/$flag"
      fi
    fi
    echo "stack sampling ${2:-off} at the next start"
    ;;
  collect)
    NAME="${2:?usage: console.sh collect NAME}"
    RUN="$ROOT/out/console_runs/$NAME"
    mkdir -p "$RUN"
    listing logs
    get=(--max-time 300 "$FTP_BASE$SD_DIR/logs/gtav.log" -o "$RUN/renut.log" -Q "-DELE $SD_DIR/logs/gtav.log" ::)
    get+=(--max-time 300 "$FTP_BASE$SD_DIR/logs/rex/rex_profile.log" -o "$RUN/rex_profile.log" ::)
    get+=(--max-time 60 "$FTP_BASE$SD_DIR/logs/rex/rex_stderr.log" -o "$RUN/rex_stderr.log" ::)
    for diag in $(grep '^frame_diag_' "$TOML/names.txt" || true); do
      get+=(--max-time 300 "$FTP_BASE$SD_DIR/logs/$diag" -o "$RUN/$diag" -Q "-DELE $SD_DIR/logs/$diag" ::)
    done
    batch "${get[@]}"
    harvest_recipes "$RUN/renut.log"
    batch "$FTP_BASE/atmosphere/crash_reports/" -l -o "$RUN/crash_reports.raw" :: \
      "$FTP_BASE/atmosphere/fatal_reports/" -l -o "$RUN/fatal_reports.raw" 2> /dev/null || true
    for kind in crash_reports fatal_reports; do
      tr -d '\r' < "$RUN/$kind.raw" 2> /dev/null | sed 's#.*/##' | grep -v '^\.*$' | sort > "$RUN/$kind.txt" || true
      rm -f "$RUN/$kind.raw"
    done
    captured=$(names shader_capture 2> /dev/null | grep -E '^(ps|vs)_[0-9a-f]{16}\.bin$' || true)
    if [ -n "$captured" ]; then
      mkdir -p "$RUN/shader_capture"
      shots=()
      for shader in $captured; do
        shots+=(--max-time 60 "$FTP_BASE$SD_DIR/shader_capture/$shader" -o "$RUN/shader_capture/$shader" ::)
      done
      batch "${shots[@]}"
      echo "shader_capture: $(echo "$captured" | wc -l | tr -d ' ') shaders the cache lacked ($RUN/shader_capture)"
    fi
    python3 "$ROOT/tools/mac/bench_windows.py" "$RUN/renut.log"
    ;;
  *)
    echo "usage: CHECKS=FILE console.sh deploy | config [SCRIPT] | shaders | swap | restore | sampler [on] | collect NAME" >&2
    exit 1
    ;;
esac

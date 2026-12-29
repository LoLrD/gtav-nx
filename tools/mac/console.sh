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
SAVED="$TOML/player_saved.toml"
CACHE="$ROOT/out/deko3d_shaders"
MAC_BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
source "$ROOT/tools/mac/shader_inputs.sh"

MODE=(--ftp-pasv --disable-epsv)
[ "${FTP_ACTIVE:-0}" = 1 ] && MODE=(--ftp-port -)
MODE+=(--connect-timeout 8 --speed-limit 1000 --speed-time 15)
UPLOADED="$ROOT/out/console_runs/uploaded.txt"
ftp() { curl -sS "${MODE[@]}" --retry 3 --retry-delay 3 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "$@"; }
batch() {
  local args=(--fail-early) part=() a
  for a in "$@" ::; do
    if [ "$a" != :: ]; then
      part+=("$a")
      continue
    fi
    [ ${#part[@]} -gt 0 ] || continue
    if [ ${#args[@]} -gt 1 ]; then args+=(--next); fi
    args+=("${MODE[@]}" --retry 3 --retry-delay 3 --retry-all-errors --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "${part[@]}")
    part=()
  done
  if [ ${#args[@]} -gt 1 ]; then curl -sS "${args[@]}"; fi
}
put() { ftp --max-time 40 --ftp-create-dirs -T "$1" "$FTP_BASE$SD_DIR/$2"; }
names() { ftp --max-time 30 "$FTP_BASE$SD_DIR/${1:+$1/}" -l | tr -d '\r' | sed 's#.*/##'; }
relist() {
  mkdir -p "$TOML"
  ftp --max-time 30 "$FTP_BASE$SD_DIR/${1:+$1/}" | tr -d '\r' > "$TOML/sizes.raw" || return 1
  awk 'NF >= 9 { print $NF }' "$TOML/sizes.raw" > "$TOML/names.txt"
  awk 'NF >= 9 { print $NF, $5 }' "$TOML/sizes.raw" > "$TOML/sizes.txt"
}
listing() {
  relist "$@" || { echo "no connection to $SWITCH_IP (console off, other IP, or sys-ftpd not running)" >&2; exit 1; }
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
same_size() { grep -qx "$2 $(stat -f%z "$1")" "$TOML/sizes.txt"; }
commands() {
  local args=() c
  for c in "$@"; do args+=(-Q "$c"); done
  curl -sS "${MODE[@]}" --max-time 30 --user "${FTP_USER:-anonymous}:${FTP_PASS:-}" "${args[@]}" -I -o /dev/null "$FTP_BASE/"
}
rename() {
  local from="$1" to="$2" replace="${3:-}" steps
  for _ in 1 2 3 4 5 6; do
    if relist; then
      if ! listed "$from" && listed "$to"; then return 0; fi
      if listed "$from"; then
        steps=("RNFR $SD_DIR/$from" "RNTO $SD_DIR/$to")
        if listed "$to"; then
          [ "$replace" = replace ] || break
          steps=("DELE $SD_DIR/$to" "${steps[@]}")
        fi
        if commands "${steps[@]}"; then continue; fi
      fi
    fi
    sleep 3
  done
  if relist && ! listed "$from" && listed "$to"; then return 0; fi
  echo "rename of $from to $to failed" >&2
  exit 1
}
send() {
  local file="$1" name="$2"
  for _ in 1 2 3; do
    if put "$file" "$name" && relist && same_size "$file" "$name"; then return 0; fi
    sleep 3
  done
  echo "$name on the console is not the $(stat -f%z "$file") bytes of $file after 3 uploads" >&2
  return 1
}
clean_player() {
  local ab_keys
  ab_keys="$(find "$ROOT/tools/mac/console/ab" -name '*.toml' ! -name play.toml -exec sed -n -E 's/^([a-z0-9_]+) *=.*/\1/p' {} + | sort -u | paste -s -d '|' -)"
  grep -v -E "^(banjo_renut_ab_[a-z_]*|gtav_native_ab_sweep_seconds|switch_profile_stacks|renut_steady_census|renut_fast_prefetches_late|[a-z0-9_]*_verify|${ab_keys}) =" "$1" || true
}
player_keys() { clean_player "$1" | sed -n -E 's/^ *([A-Za-z0-9_]+) *=.*/\1/p' | sort -u; }
no_player() {
  local copy=""
  if [ -s "$SAVED" ]; then copy="$SAVED"; elif [ -s "$TOML/gtav.toml" ]; then copy="$TOML/gtav.toml"; fi
  echo "$1; nothing was sent" >&2
  if [ -n "$copy" ]; then
    echo "the last copy on this Mac: $copy ($(stat -f '%Sm' -t '%Y-%m-%d %H:%M' "$copy")); PLAYER=$copy takes it" >&2
  else
    echo "no copy in $TOML" >&2
  fi
  echo "PLAYER=/dev/null writes the test keys alone" >&2
  exit 1
}
get_player() {
  local name="$1" lost
  ftp --max-time 30 "$FTP_BASE$SD_DIR/$name" -o "$TOML/player.toml"
  [ -s "$TOML/player.toml" ] || no_player "$name on the console is empty"
  same_size "$TOML/player.toml" "$name" || no_player "$name came down cut"
  if [ "$name" = gtav.toml.new ] && [ -n "$(tail -c 1 "$TOML/player.toml")" ]; then no_player "$name on the console is cut"; fi
  [ -s "$SAVED" ] || return 0
  lost="$(comm -23 <(player_keys "$SAVED") <(player_keys "$TOML/player.toml") | paste -s -d ' ' -)"
  [ -z "$lost" ] || no_player "$name on the console lost the player's keys: $lost"
}
fetch_player() {
  if [ -n "${PLAYER:-}" ]; then
    cat "$PLAYER" > "$TOML/player.toml"
    if [ -f "$SAVED" ] && ! cmp -s "$PLAYER" "$SAVED"; then mv "$SAVED" "$TOML/player_saved_$(date '+%Y-%m-%d_%H%M%S').toml"; fi
  elif listed gtav.toml; then
    get_player gtav.toml
  elif listed gtav.toml.new; then
    get_player gtav.toml.new
    rename gtav.toml.new gtav.toml
    echo "gtav.toml was missing on the console: finished the rename of gtav.toml.new"
  elif [ -s "$SAVED" ] || [ -s "$TOML/gtav.toml" ] || grep -q -E '\.nro$|^renut_bench\.txt$' "$TOML/names.txt"; then
    no_player "neither gtav.toml nor gtav.toml.new is on the console"
  else
    return 0
  fi
  clean_player "$TOML/player.toml" > "$TOML/player.clean.toml"
  mv "$TOML/player.clean.toml" "$TOML/player.toml"
  if [ -s "$TOML/player.toml" ]; then
    cp "$TOML/player.toml" "$SAVED.new"
    mv "$SAVED.new" "$SAVED"
  fi
}
fetch_inputs() {
  rm -f "$TOML/player.toml" "$CACHE/console.bin" "$CACHE/console_list.new.bin"
  if [ "$1" = config ]; then
    fetch_player
  elif listed pipeline_list.bin; then
    ftp --max-time 600 "$FTP_BASE$SD_DIR/pipeline_list.bin" -o "$CACHE/console_list.new.bin"
  fi
}
put_config() {
  send "$TOML/gtav.toml" gtav.toml.new || { echo "gtav.toml on the console is untouched" >&2; exit 1; }
  rename gtav.toml.new gtav.toml replace
  send "$1" renut_bench.txt || exit 1
}
check_config() {
  listing
  same_size "$TOML/gtav.toml" gtav.toml || { echo "gtav.toml on the console is not the one sent ($TOML/gtav.toml)" >&2; exit 1; }
  same_size "$1" renut_bench.txt || { echo "renut_bench.txt on the console is not the one sent ($1)" >&2; exit 1; }
}
build_config() {
  python3 "$ROOT/tools/mac/toml_overlay.py" "$TOML/player.toml" "$ROOT/tools/mac/console/gtav.toml" "$TOML/gtav.toml"
  for set in ${AB:-}; do
    mv "$TOML/gtav.toml" "$TOML/bench.toml"
    python3 "$ROOT/tools/mac/toml_overlay.py" "$TOML/bench.toml" "$ROOT/tools/mac/console/ab/$set.toml" "$TOML/gtav.toml"
    echo "A/B set $set on top of the test keys"
  done
}
build_cache() {
  [ -s "$CACHE/console_list.new.bin" ] && mv "$CACHE/console_list.new.bin" "$ROOT/shaders/gtav/pipeline_list_console.bin"
  if [ "${SHADERS:-}" != 1 ] && up_to_date cache "$(inputs_sum cache)"; then
    echo "shader cache: nothing it is made from has changed (SHADERS=1: build it anyway)"
    return 0
  fi
  heavy_lock "console cache $(basename "$ROOT")"
  PYTHON=python3 bash "$ROOT/tools/gtav_shader_cache.sh" "$CACHE"
  made_from cache "$(inputs_sum cache)"
}
cache_part() {
  CACHE_PART=()
  on_console deko3d_shaders.bin "$CACHE/deko3d_shaders.bin" && return 0
  CACHE_PART=(-T "$CACHE/deko3d_shaders.bin" "$FTP_BASE$SD_DIR/deko3d_shaders.bin")
  if [ -s "$CACHE/deko3d_shaders.bin.idx" ]; then
    CACHE_PART+=(-T "$CACHE/deko3d_shaders.bin.idx" "$FTP_BASE$SD_DIR/deko3d_shaders.bin.idx")
  elif listed deko3d_shaders.bin.idx; then CACHE_PART+=(-Q "-DELE $SD_DIR/deko3d_shaders.bin.idx"); fi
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
    build_cache
    cache_part
    nro_part=(--ftp-create-dirs -T "$NRO" "$FTP_BASE$SD_DIR/$target" ::)
    on_console "$target" "$NRO" && nro_part=()
    put_config "$ROOT/tools/mac/console/bench.txt"
    batch ${nro_part[@]+"${nro_part[@]}"} ${CACHE_PART[@]+"${CACHE_PART[@]}"}
    note_uploaded "$target" "$NRO"
    note_uploaded deko3d_shaders.bin "$CACHE/deko3d_shaders.bin"
    record_deploy "$target" "$tag"
    check_config "$ROOT/tools/mac/console/bench.txt"
    echo "uploaded to $SD_DIR: $([ ${#nro_part[@]} -gt 0 ] && echo "$target, " || echo "($target unchanged) ")gtav.toml with the test keys, renut_bench.txt, $([ ${#CACHE_PART[@]} -gt 0 ] && echo "deko3d_shaders.bin ($tag)" || echo "(deko3d_shaders.bin unchanged)")"
    echo
    echo "what to check in this run ($CHECKS):"
    cat "$CHECKS"
    ;;
  config)
    listing
    fetch_inputs config
    build_config
    put_config "${2:-$ROOT/tools/mac/console/bench.txt}"
    check_config "${2:-$ROOT/tools/mac/console/bench.txt}"
    echo "uploaded to $SD_DIR: gtav.toml with the test keys, renut_bench.txt from ${2:-bench.txt}"
    ;;
  mods)
    folder="${2:?the folder of the mods}"
    (cd "$folder" && find . -type f ! -name '.*') | while read -r file; do put "$folder/$file" "$(basename "$folder")/${file#./}" </dev/null; done
    echo "uploaded to $SD_DIR/$(basename "$folder"): $(find "$folder" -name main.lua | wc -l | tr -d ' ') mods"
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
    if names logs/rex | grep -qx rex_profile.prev.log; then
      get+=(--max-time 300 "$FTP_BASE$SD_DIR/logs/rex/rex_profile.prev.log" -o "$RUN/rex_profile.prev.log" ::)
    fi
    if names logs/rex | grep -qx rex_frames.log; then
      get+=(--max-time 120 "$FTP_BASE$SD_DIR/logs/rex/rex_frames.log" -o "$RUN/rex_frames.log" -Q "-DELE $SD_DIR/logs/rex/rex_frames.log" ::)
    fi
    if names | grep -qx deko3d.log; then
      get+=(--max-time 60 "$FTP_BASE$SD_DIR/deko3d.log" -o "$RUN/deko3d.log" ::)
    fi
    batch "${get[@]}"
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
    clips=$(names capturas 2> /dev/null | grep -E '^captures_[0-9_]+\.tar$|^(clip|hud)_[A-Za-z0-9_]+\.(rgba|bgra|txt)$' || true)
    if [ -n "$clips" ]; then
      mkdir -p "$RUN/capturas"
      pictures=()
      for clip in $clips; do
        pictures+=(--max-time 900 "$FTP_BASE$SD_DIR/capturas/$clip" -o "$RUN/capturas/$clip" -Q "-DELE $SD_DIR/capturas/$clip" ::)
      done
      batch "${pictures[@]}"
      echo "capturas ($RUN/capturas):"
      python3 "$ROOT/tools/mac/captures.py" "$RUN/capturas"
    fi
    python3 "$ROOT/tools/mac/bench_windows.py" "$RUN/renut.log"
    ;;
  *)
    echo "usage: CHECKS=FILE console.sh deploy | config [SCRIPT] | shaders | swap | restore | sampler [on] | collect NAME" >&2
    exit 1
    ;;
esac

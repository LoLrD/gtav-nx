#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
source "$ROOT/tools/mac/heavy_lock.sh"
heavy_lock "run_app $(basename "$ROOT")"
BUILD="${BUILD_DIR:-$ROOT/app/out/mac}"
DATA="${GTAV_DATA:-$(cd "$ROOT/../data" && pwd)}"
NAME="${1:-run}"
SECONDS_TO_RUN="${2:-90}"
shift $(( $# > 2 ? 2 : $# ))
RUN="$ROOT/out/mac_runs/$NAME"

if pgrep -x gtav > /dev/null; then
  echo "a game copy is already running" >&2
  exit 1
fi
python3 "$ROOT/tools/mac/mac_memory.py" library "$BUILD/librexruntime.dylib"
mkdir -p "$RUN"
rm -f "$RUN/$NAME.log"
cd "$BUILD"
export DYLD_LIBRARY_PATH="$BUILD/vulkan/lib${DYLD_LIBRARY_PATH:+:$DYLD_LIBRARY_PATH}"
export VK_DRIVER_FILES="$BUILD/vulkan/share/vulkan/icd.d/MoltenVK_icd.json"
export VK_ICD_FILENAMES="$VK_DRIVER_FILES"
if [ "${SWITCH_SETTINGS:-1}" = 1 ]; then
  while IFS= read -r -d '' setting; do
    export "$setting"
  done < <(python3 "$ROOT/tools/mac/switch_env.py")
fi
ROUGH=""
if heavy_other_runs; then ROUGH=1; fi
BEFORE="$(python3 "$ROOT/tools/mac/mac_memory.py" without_owner)"
ROOM="$(python3 "$ROOT/tools/mac/mac_memory.py" headroom)"
if [ "${SOCKET_CHECK:-0}" = 1 ]; then
  clang -O2 -dynamiclib "$ROOT/tools/online/socket_check.c" -o "$RUN/socket_check.dylib"
  export DYLD_INSERT_LIBRARIES="$RUN/socket_check.dylib"
fi
./gtav "--log_file=$RUN/$NAME.log" --audio_mute=true --headless=true --fullscreen=false \
  "--window_hidden=${WINDOW_HIDDEN:-true}" "--game_data_root=$DATA/game" \
  "--update_data_root=$DATA/update" "--user_data_root=$DATA/user" --log_file_writer=false \
  "--gtav_settings_file=${SETTINGS_FILE:-false}" "$@" \
  > "$RUN/stdout.txt" 2> "$RUN/stderr.txt" &
PID=$!
unset DYLD_INSERT_LIBRARIES
echo "started pid $PID"
for _ in $(seq "$SECONDS_TO_RUN"); do
  kill -0 "$PID" 2> /dev/null || break
  sleep 1
done
if kill -0 "$PID" 2> /dev/null; then
  kill -9 "$PID"
  echo "stopped pid $PID after $SECONDS_TO_RUN s"
else
  wait "$PID" && echo "exited by itself with code 0" || echo "exited by itself with code $?"
fi
tail -n 25 "$RUN/$NAME.log" 2> /dev/null || true
WAITED=0
while :; do
  PAUSE=$((WAITED ? 10 : 5))
  sleep "$PAUSE"
  WAITED=$((WAITED + PAUSE))
  AFTER="$(python3 "$ROOT/tools/mac/mac_memory.py" without_owner)"
  LEFT=$((AFTER - BEFORE))
  LOST=$((ROOM - $(python3 "$ROOT/tools/mac/mac_memory.py" headroom)))
  if heavy_other_runs; then ROUGH=1; fi
  if [ "$LEFT" -gt "${LEFT_MAX_MB:-200}" ] && [ "$LOST" -ge $((LEFT / 2)) ]; then LEAK=1; else LEAK=""; fi
  if [ -n "$ROUGH" ] || [ -z "$LEAK" ] || [ "$WAITED" -ge "${LEFT_WAIT_S:-360}" ]; then break; fi
done
printf 'memory without an owner after the run: %+d MB (%d before, %d after %d s), free memory and swap lost %d MB%s\n' \
  "$LEFT" "$BEFORE" "$AFTER" "$WAITED" "$LOST" "${ROUGH:+, rough: a build ran beside it}"
if [ -z "$ROUGH" ] && [ -n "$LEAK" ]; then
  echo "!!!!!!!!!! THE RUN LEFT $LEFT MB OF MEMORY TAKEN FOR $WAITED S: start no more games, tell the managing session !!!!!!!!!!" >&2
fi

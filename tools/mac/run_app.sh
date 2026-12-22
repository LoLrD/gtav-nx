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
./gtav "--log_file=$RUN/$NAME.log" --audio_mute=true --headless=true --fullscreen=false \
  "--window_hidden=${WINDOW_HIDDEN:-true}" "--game_data_root=$DATA/game" \
  "--update_data_root=$DATA/update" "--user_data_root=$DATA/user" --log_file_writer=false \
  "--gtav_settings_file=${SETTINGS_FILE:-false}" "$@" \
  > "$RUN/stdout.txt" 2> "$RUN/stderr.txt" &
PID=$!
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

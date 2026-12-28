#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
BUILD="$(cd "${BUILD_DIR:-$ROOT/app/out/mac}" && pwd)"
DATA="$(cd "${GTAV_DATA:-$ROOT/../data}" && pwd)"
PLAYER="${PARTNER_DATA:-$DATA/partner}"
RUN="$ROOT/out/mac_runs/partner"
COMMAND="$BUILD/logs/native_cmd"

usage() {
  cat >&2 <<'TEXT'
usage: partner.sh create            start the game on the Mac, go online, create a game; the code goes to out/mac_runs/partner/code.txt
       partner.sh join <code>       the same, but come into the friend's game
       partner.sh come | ride | out | where    beside the friend | into their car | out of the car | how far they are
       partner.sh car <model>       a car with this copy at the wheel, for example: car ADDER
       partner.sh drive <x> <y> <z> drive the car there
       partner.sh yes | no          answer the game's question
       partner.sh race              open a one lap race and invite everybody; then: partner.sh start
       partner.sh start             start the race from its lobby
       partner.sh look              a picture of the partner's screen
       partner.sh journal           what the line, the frames and the memory did
       partner.sh leave | quit      leave GTA Online | close the game
settings: BUILD_DIR, GTAV_DATA, PARTNER_DATA (a folder with user/), SECONDS_TO_RUN (3600), PARTNER_NAME (Banjo)
TEXT
  exit 2
}

say() {
  for line in "$@"; do
    for _ in $(seq 60); do [ -f "$COMMAND" ] || break; sleep 0.25; done
    echo "$line" > "$COMMAND.new"
    mv "$COMMAND.new" "$COMMAND"
  done
  for _ in $(seq 60); do [ -f "$COMMAND" ] || return 0; sleep 0.25; done
  echo "the game does not take commands" >&2
  exit 1
}
press() { for button in "$@"; do say "set gtav_online_pad $button"; sleep 1.4; done; }

look() {
  local name="partner$(date +%H%M%S)"
  say "clip $name 1"
  sleep 1.5
  "$ROOT/out/venv/bin/python" - "$BUILD" "$name" "$RUN/screen.png" <<'PY'
import glob, os, re, sys
from PIL import Image
build, name, out = sys.argv[1:]
with open(max(glob.glob(build + '/capturas/*.tar'), key=os.path.getmtime), 'rb') as f:
    data = f.read()
at = 0
while at + 512 <= len(data) and data[at]:
    entry, size = data[at:at + 100].split(b'\0')[0].decode(), int(data[at + 124:at + 136].split(b'\0')[0], 8)
    found = re.search(name + r'\..*\.(\d+)x(\d+)\.rgba$', entry)
    if found:
        width, height = map(int, found.groups())
        Image.frombytes('RGBA', (width, height), data[at + 512:at + 512 + size]).convert('RGB').save(out)
        print(out)
    at += 512 + (size + 511) // 512 * 512
PY
}

heard() {
  until grep -q "$1" "$RUN/partner.log" 2> /dev/null; do
    pgrep -f "log_file=$RUN/partner.log" > /dev/null || exit 1
    sleep 1
  done
}
enter_and_invite() {
  heard "the game sees the network"
  sleep 2
  press A A A A
  heard "freemode 1; transition 66"
  sleep 6
  press START
  sleep 1.5
  press RIGHT A DOWN DOWN A
  sleep 3
  press A B B
}
enter_by_code() {
  heard "the game sees the network"
  sleep 2
  press A DOWN A
}

play() {
  local enter="$1" typed="$2"
  [ -d "$PLAYER/user" ] || { echo "no player's data in $PLAYER/user" >&2; exit 1; }
  if pgrep -x gtav > /dev/null; then echo "a game copy is already running" >&2; exit 1; fi
  mkdir -p "$RUN" "$BUILD/logs" "$BUILD/capturas"
  rm -f "$RUN/partner.log" "$RUN/code.txt" "$BUILD/logs/room_code" "$COMMAND"
  printf '%s quit\n' "${SECONDS_TO_RUN:-3600}" > "$RUN/bench.txt"
  export DYLD_LIBRARY_PATH="$BUILD/vulkan/lib" VK_DRIVER_FILES="$BUILD/vulkan/share/vulkan/icd.d/MoltenVK_icd.json"
  export VK_ICD_FILENAMES="$VK_DRIVER_FILES"
  while IFS= read -r -d '' setting; do export "$setting"; done < <(python3 "$ROOT/tools/mac/switch_env.py")
  cd "$BUILD"
  ./gtav "--log_file=$RUN/partner.log" --log_file_writer=false --audio_mute=true --headless=true --fullscreen=false \
    --window_hidden=true "--game_data_root=$DATA/game" "--update_data_root=$DATA/update" "--user_data_root=$PLAYER/user" \
    --gtav_settings_file=false --gtav_debug_commands=true "--gtav_bench_script=$RUN/bench.txt" --banjo_video_clips=true \
    ${typed:+"--headless_keyboard_text=$typed"} "--gtav_online_name=${PARTNER_NAME:-Banjo}" --banjo_xma_frame_cache_mb=16 \
    --gtav_online_log=true "--gtav_online_upnp=${PARTNER_UPNP:-false}" "--input_script=50:START,53:RIGHT,55:RIGHT,57:RIGHT,59:RIGHT,62:RIGHT" \
    > "$RUN/partner.out" 2>&1 &
  local game=$!
  echo "the game is starting, pid $game"
  "$enter" &
  while kill -0 "$game" 2> /dev/null; do
    if [ -f "$BUILD/logs/room_code" ] && ! cmp -s "$BUILD/logs/room_code" "$RUN/code.txt"; then
      cp "$BUILD/logs/room_code" "$RUN/code.txt"
      echo "code: $(cat "$RUN/code.txt")"
    fi
    sleep 1
  done
  wait "$game" && echo "the game is closed" || echo "the game ended with code $?"
}

[ $# -ge 1 ] || usage
case "$1" in
  create | join)
    if [ -z "${PARTNER_INSIDE:-}" ]; then PARTNER_INSIDE=1 exec "$ROOT/tools/mac/heavy.sh" "run_app partner" "$0" "$@"; fi
    if [ "$1" = create ]; then play enter_and_invite ""; else play enter_by_code "${2:?the code}"; fi ;;
  come | ride | out | where) say "set gtav_online_partner $1"; sleep 1; grep "\] partner" "$RUN/partner.log" | tail -1 | sed 's/.*\] partner/partner/' ;;
  car) say "set gtav_online_car ${2:?a model}" ;;
  drive) say "autodrive ${2:?} ${3:?} ${4:?} 18 786603" ;;
  yes) press A ;;
  no) press B ;;
  race)
    press START
    sleep 1.5
    press RIGHT A A DOWN A A DOWN A DOWN DOWN DOWN DOWN A
    sleep 3
    press A
    sleep 25
    press DOWN LEFT LEFT LEFT LEFT UP UP A
    sleep 4
    press DOWN DOWN A
    sleep 3
    look ;;
  start) press DOWN DOWN DOWN DOWN DOWN DOWN A; sleep 3; look ;;
  look) look ;;
  journal) grep -E "journal:|the game says|friend is on the line|nothing from the friend|room is left|\[online\] (on|off)$" "$RUN/partner.log" | cut -c12-20,49- ;;
  leave) press START; sleep 1.5; press RIGHT A UP A; sleep 3; press A ;;
  quit) pkill -TERM -f "log_file=$RUN/partner.log" ;;
  *) usage ;;
esac

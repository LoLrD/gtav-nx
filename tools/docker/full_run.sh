#!/usr/bin/env bash
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
if [ -z "${HEAVY_LOCK_HELD:-}" ]; then
  export HEAVY_LOCK_DIR="$HOME/work/gtav/build.lock" HEAVY_QUEUE_DIR="$HOME/work/gtav/build.queue"
  exec "$ROOT/tools/mac/heavy.sh" "full docker run $(basename "$ROOT")" "$0"
fi

DATA="${DATA:-$ROOT/../data}"
NEED_GB="${NEED_GB:-65}"
EVERY=10
RESULT="$ROOT/out/full-run"
CLONE="$RESULT/work/gtav-nx clone"
FILES="$RESULT/work/game files"
DISCS="$RESULT/work/my discs"
CARD="$CLONE/out/sd/switch/gtav-nx"
LOGS="$CLONE/out/logs"
CHECKER=python:3.12-alpine
bad=0

say() { echo "$(date '+%m-%d %H:%M:%S') $*" | tee -a "$RESULT/log.txt"; }

check() {
  local what="$1"
  shift
  if "$@" > /dev/null 2>&1; then
    echo "ok    $what" >> "$RESULT/checks.txt"
  else
    echo "FAIL  $what" >> "$RESULT/checks.txt"
    bad=1
  fi
}

free_gb() { df -g "$ROOT" | awk 'NR == 2 {print $4}'; }
free_memory() { memory_pressure -Q | awk '/free percentage/ {print int($NF)}'; }
running() { [ -n "$(docker ps -q --filter 'name=^gtav-nx-build$')" ]; }
counted() { grep -oE '^(\[| +)[0-9]+/[0-9]+(\]|$)' "$LOGS/$1.log" 2> /dev/null | tail -n 1 | tr -d '[] '; }
percent() { counted "$1" | awk -F/ '{print int($1 * 100 / $2)}'; }

clean() {
  if running; then
    docker kill gtav-nx-build > /dev/null
    while docker container inspect gtav-nx-build > /dev/null 2>&1; do sleep 1; done
  fi
  [ ! -d "$RESULT/work" ] || rm -r "${RESULT:?}/work"
  [ -z "$(docker volume ls -q --filter 'name=^gtav-nx-work$')" ] || docker volume rm gtav-nx-work > /dev/null
}

report() {
  if [ "$1" = 0 ]; then echo "PASSED"; else echo "FAILED (code $1)"; fi
  echo
  cat "$RESULT/checks.txt"
  echo
  echo "step, minutes at work, peak memory of the build in MB, least memory left in Docker in MB"
  awk -v every="$EVERY" '
    $2 != "-" {n[$2]++; if ($3 > peak[$2]) peak[$2] = $3; if (!($2 in least) || $4 < least[$2]) least[$2] = $4}
    END {for (s in n) printf "%-8s %6.1f %7d %7d\n", s, n[s] * every / 60, peak[s], least[s]}' "$RESULT/samples.txt" | sort
  echo
  grep -E '##|done in|exit code|Ready|failed|sizes' "$RESULT/log.txt"
}

finish() {
  local code=$?
  trap - EXIT
  [ ! -d "$LOGS" ] || cp -R "$LOGS" "$RESULT/"
  [ ! -f "$CARD/deko3d_shaders.bin" ] || cp -c "$CARD/gtav-nx.nro" "$CARD/deko3d_shaders.bin" "$RESULT/"
  clean
  say "cleaned up, $(free_gb) GB free"
  report "$code" > "$RESULT/result.txt"
  cat "$RESULT/result.txt"
  exit "$code"
}

sample() {
  local step=- memory
  ! running || step="$(basename "$(ls -t "$LOGS"/*.log 2> /dev/null | head -n 1)" .log)"
  memory="$(docker exec gtav-nx-build awk '
    FILENAME ~ /memory.stat/ && $1 == "anon" {used = int($2 / 1e6)}
    $1 == "MemAvailable:" {left = int($2 / 1000)}
    END {print used, left}' /sys/fs/cgroup/memory.stat /proc/meminfo 2> /dev/null)" || step=-
  echo "$(date '+%H:%M:%S') ${step:--} ${memory:-0 0} mac $(free_memory)% disk $(free_gb)" >> "$RESULT/samples.txt"
}

wait_for_memory() {
  local minute
  for minute in 1 2 3 4 5 6 7 8 9 10 11 12; do
    [ "$(free_memory)" -lt 35 ] || return 0
    sleep 60
  done
  say "## the memory did not come back"
  exit 4
}

time_to_stop() {
  case "$1" in
    "") return 1 ;;
    pack) [ -f "$CARD/data/game/sfx/audio_cs.rpf" ] ;;
    *) [ "$(percent "$1")" -ge "$2" ] 2> /dev/null ;;
  esac
}

build() {
  local stop="${1:-}" at="${2:-0}" sent low pid
  while true; do
    sent="" low=0
    say "## start, to be stopped in: ${stop:-nothing}"
    (cd "$CLONE" && ./build.sh "$DISCS" 2>&1; echo "exit code $?") | while IFS= read -r line; do say "$line"; done &
    pid=$!
    while kill -0 "$pid" 2> /dev/null; do
      sleep "$EVERY"
      sample
      [ -z "$sent" ] && running || continue
      if [ "$(free_memory)" -lt 25 ]; then low=$(( low + 1 )); else low=0; fi
      if [ "$low" -ge 3 ]; then
        sent=memory
        say "## the Mac is short of memory, pausing"
      elif time_to_stop "$stop" "$at"; then
        sent=stop
        say "## stopping in $stop $(counted "$stop")"
      fi
      [ -z "$sent" ] || docker kill -s INT gtav-nx-build > /dev/null
    done
    wait "$pid"
    [ "$sent" = memory ] || break
    wait_for_memory
  done
  last="$(grep 'exit code' "$RESULT/log.txt" | tail -n 1 | sed 's/.*exit code //')"
  [ -z "$stop" ] || check "stopped in $stop: code $last, 130 expected" [ "$last" = 130 ]
}

mkdir -p "$RESULT"
clean
for name in log.txt checks.txt samples.txt result.txt; do : > "$RESULT/$name"; done
trap finish EXIT
trap 'exit 143' TERM INT
say "free: $(free_gb) GB of disk, $(free_memory)% of memory"
if [ "$(free_gb)" -lt "$NEED_GB" ]; then
  say "## less than $NEED_GB GB of free disk space"
  exit 3
fi

mkdir -p "$FILES/game/sfx" "$FILES/update" "$FILES/user/0000000000000000/545408A7"
cp -c "$DATA"/game/*.rpf "$DATA"/game/default.xex "$DATA"/game/default.xexp "$DATA"/game/nxeart "$FILES/game/" || exit 1
cp -c "$DATA"/game/sfx/*.rpf "$FILES/game/sfx/" || exit 1
cp -c "$DATA/update/update.rpf" "$FILES/update/" || exit 1
cp -Rc "$DATA/user/0000000000000000/545408A7/00000002" "$FILES/user/0000000000000000/545408A7/" || exit 1
git clone -q "$ROOT" "$CLONE" && git -C "$CLONE" checkout -q --detach "$(git -C "$ROOT" rev-parse HEAD)" || exit 1
head="$(git -C "$CLONE" log -1 --format=%h --abbrev=10 -- . ':(exclude)docs' ':(exclude)*.md')"
say "## commit $(git -C "$CLONE" log -1 --format='%h %s')"
python3 -B "$CLONE/tools/docker/make_discs.py" "$FILES" "$DISCS" || exit 1

build nro 30
first="$(counted nro)"
build cache 40
again="$(counted nro)"
check "the program went on: ${first#*/} files at first, ${again#*/} after the stop" [ "${again#*/}" -lt "${first#*/}" ]
build pack
merged="$(grep -oE '[0-9]+ in the merged cache' "$LOGS/cache.log" | head -n 1)"
check "the shader cache went on: $merged" [ "${merged%% *}" -gt 0 ]
packed="$(stat -f %m "$CARD/data/game/sfx/audio_cs.rpf")"
build
check "the build went to the end" [ "$last" = 0 ]
[ "$last" = 0 ] || exit 1
check "packing went on, finished archives were kept" [ "$packed" = "$(stat -f %m "$CARD/data/game/sfx/audio_cs.rpf")" ]
check "the game files for the card are complete" python3 -B "$CLONE/tools/check_game_data.py" "$CARD/data"
check "update.rpf is unchanged" cmp "$CARD/data/update/update.rpf" "$FILES/update/update.rpf"
check "the unpacked discs equal the original files" docker run --rm -v gtav-nx-work:/w:ro -v "$FILES:/files:ro" "$CHECKER" \
  diff -r /w/out/game /files
stamp="$(strings -a "$CARD/gtav-nx.nro" | grep -m 1 'switch build')"
check "the NRO is of this commit: $stamp" [ "${stamp##* }" = "$head" ]
size="$(stat -f %z "$CARD/deko3d_shaders.bin")"
check "the shader cache has $size bytes" [ "$size" -gt 90000000 ]
check "the clone is as clean as before" [ -z "$(git -C "$CLONE" status --short)" ]
say "sizes: card $(du -sh "$CARD" | cut -f1), build $(docker run --rm -v gtav-nx-work:/w:ro "$CHECKER" du -sh /w | cut -f1)"
say "## once more, nothing changed"
build
check "a second build with nothing changed" [ "$last" = 0 ]
exit "$bad"

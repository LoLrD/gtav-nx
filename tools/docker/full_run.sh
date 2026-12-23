#!/usr/bin/env bash
set -uo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
MODE="${1:-all}"
case "$MODE" in
  all | resume | clean) ;;
  *)
    echo "usage: tools/docker/full_run.sh [all|resume|clean]" >&2
    echo "  all     a clean clone, the image from nothing, three stops, the whole build, the checks" >&2
    echo "  resume  go on with the clone and the build of a run that failed, with the commits made since" >&2
    echo "  clean   remove the clone, the disc images, the build and the old image of a run" >&2
    exit 2
    ;;
esac
if [ -z "${HEAVY_LOCK_HELD:-}" ] && [ "$MODE" != clean ]; then
  export HEAVY_LOCK_DIR="$HOME/work/gtav/build.lock" HEAVY_QUEUE_DIR="$HOME/work/gtav/build.queue" HEAVY_STALL_MIN=40
  exec "$ROOT/tools/mac/heavy.sh" "full docker run $(basename "$ROOT")" "$0" "$MODE"
fi

DATA="${DATA:-$ROOT/../data}"
NEED_GB="${NEED_GB:-95}"
NEED_MEMORY="${NEED_MEMORY:-50}"
EVERY=10
RESULT="$ROOT/out/full-run"
CLONE="$RESULT/work/gtav-nx clone"
FILES="$RESULT/work/game files"
DISCS="$RESULT/work/my discs"
CARD="$CLONE/out/sd/switch/gtav-nx"
LOGS="$CLONE/out/logs"
CHECKER=python:3.12-alpine
IMAGE=gtav-nx-build
FACTS="$RESULT/facts"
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
  ! docker image inspect "$IMAGE:before" > /dev/null 2>&1 || docker image rm "$IMAGE:before" > /dev/null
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
  [ ! -f "$CARD/deko3d_shaders.bin" ] || cp -c "$CARD/gtav-nx.nro" "$CARD/deko3d_shaders.bin" "$RESULT/"
  ! running || docker kill "$IMAGE" > /dev/null 2>&1
  say "$(free_gb) GB free; the build is kept until tools/docker/full_run.sh clean"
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
  for minute in {1..30}; do
    [ "$(free_memory)" -lt "$1" ] || return 0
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
    BUILDS=$(( ${BUILDS:-0} + 1 ))
    [ ! -d "$LOGS" ] || cp -R "$LOGS" "$RESULT/logs.$(date '+%H%M')-$BUILDS"
    [ "$sent" = memory ] || break
    wait_for_memory 35
  done
  last="$(grep 'exit code' "$RESULT/log.txt" | tail -n 1 | sed 's/.*exit code //')"
  [ -z "$stop" ] || check "stopped in $stop: code $last, 130 expected" [ "$last" = 130 ]
}

in_volume() { docker run --rm -v gtav-nx-work:/gtav-nx -v "$FACTS:/facts" -w /gtav-nx --entrypoint bash "$IMAGE" -euo pipefail -c "$1"; }

facts() {
  mkdir -p "$FACTS"
  in_volume '
    B=app/out/switch-release
    sums() { (cd "$1" && find . -type f | sort | xargs sha256sum) > "/facts/$2.sha256"; }
    sums app/generated generated
    sums "$B/renut_gpu/host_shaders" host_shaders
    sums app/out/renut_switch shader_package
    sums out/deko3d_shaders/glsl_opt glsl
    sha256sum out/renut_image.bin out/deko3d_shaders/shader_cache_deko3d.cpp out/deko3d_tools/uam-build/uam > /facts/files.sha256
    cp "$B/CMakeCache.txt" "$B/build.ninja" "$B/compile_commands.json" "$B/renut.map" "$B/renut.stripped.elf" /facts/
    python3 tools/code_files.py --check pgo-inplace > /facts/profile.txt
    python3 tools/hot_shards.py --check pgo-inplace >> /facts/profile.txt
    DEVKITPRO=/opt/devkitpro python3 tools/pgo_profile_check.py "$B" >> /facts/profile.txt || true'
}

prepare() {
  mkdir -p "$FILES/game/sfx" "$FILES/update" "$FILES/user/0000000000000000/545408A7"
  cp -c "$DATA"/game/*.rpf "$DATA"/game/default.xex "$DATA"/game/default.xexp "$DATA"/game/nxeart "$FILES/game/" || exit 1
  cp -c "$DATA"/game/sfx/*.rpf "$FILES/game/sfx/" || exit 1
  cp -c "$DATA/update/update.rpf" "$FILES/update/" || exit 1
  cp -Rc "$DATA/user/0000000000000000/545408A7/00000002" "$FILES/user/0000000000000000/545408A7/" || exit 1
  git clone -q "$ROOT" "$CLONE" || exit 1
  python3 -B "$ROOT/tools/docker/make_discs.py" "$FILES" "$DISCS" || exit 1
}

build_image() {
  local start=$SECONDS
  ! docker image inspect "$IMAGE" > /dev/null 2>&1 || docker tag "$IMAGE" "$IMAGE:before"
  docker build --no-cache --progress plain -t "$IMAGE" --build-arg "TARGETARCH=$(docker version -f '{{.Server.Arch}}')" \
    "$CLONE/tools/docker" > "$RESULT/image.log" 2>&1 || { tail -n 20 "$RESULT/image.log"; exit 1; }
  say "## the image from nothing: $(( (SECONDS - start + 30) / 60 )) min"
}

stops() {
  local first again merged
  build nro 30
  first="$(counted nro)"
  build cache 40
  again="$(counted nro)"
  check "the program went on: ${first#*/} files at first, ${again#*/} after the stop" [ "${again#*/}" -lt "${first#*/}" ]
  build pack
  merged="$(grep -oE '[0-9]+ in the merged cache' "$LOGS/cache.log" | head -n 1)"
  check "the shader cache went on: $merged" [ "${merged%% *}" -gt 0 ]
  packed="$(stat -f %m "$CARD/data/game/sfx/audio_cs.rpf")"
}

mkdir -p "$RESULT"
if [ "$MODE" = clean ]; then
  clean
  echo "$(free_gb) GB free"
  exit 0
fi
if [ "$MODE" = all ]; then
  clean
  rm -rf "$RESULT"/logs.* "$FACTS"
  for name in log.txt checks.txt samples.txt result.txt; do : > "$RESULT/$name"; done
fi
trap finish EXIT
trap 'exit 143' TERM INT
say "free: $(free_gb) GB of disk, $(free_memory)% of memory"
if [ "$MODE" = all ] && [ "$(free_gb)" -lt "$NEED_GB" ]; then
  say "## less than $NEED_GB GB of free disk space"
  exit 3
fi
wait_for_memory "$NEED_MEMORY"

[ "$MODE" = resume ] || prepare
git -C "$CLONE" fetch -q origin && git -C "$CLONE" checkout -q --detach "$(git -C "$ROOT" rev-parse HEAD)" || exit 1
head="$(git -C "$CLONE" log -1 --format=%h --abbrev=10 -- . ':(exclude)docs' ':(exclude)*.md')"
say "## commit $(git -C "$CLONE" log -1 --format='%h %s')"

packed=""
if [ "$MODE" = all ]; then
  build_image
  stops
fi
build
check "the build went to the end" [ "$last" = 0 ]
[ "$last" = 0 ] || exit 1
[ -z "$packed" ] || check "packing went on, finished archives were kept" [ "$packed" = "$(stat -f %m "$CARD/data/game/sfx/audio_cs.rpf")" ]
check "the game files for the card are complete" python3 -B "$CLONE/tools/check_game_data.py" "$CARD/data"
check "update.rpf is unchanged" cmp "$CARD/data/update/update.rpf" "$FILES/update/update.rpf"
check "the unpacked discs equal the original files" docker run --rm -v gtav-nx-work:/w:ro -v "$FILES:/files:ro" "$CHECKER" \
  diff -r /w/out/game /files
stamp="$(strings -a "$CARD/gtav-nx.nro" | grep -m 1 'switch build')"
check "the NRO is of this commit: $stamp" [ "${stamp##* }" = "$head" ]
size="$(stat -f %z "$CARD/deko3d_shaders.bin")"
check "the shader cache has $size bytes" [ "$size" -gt 90000000 ]
check "the clone is as clean as before" [ -z "$(git -C "$CLONE" status --short)" ]
say "sizes: card $(du -sh "$CARD" | cut -f1), build $(docker run --rm -v gtav-nx-work:/w:ro "$CHECKER" du -sh /w | cut -f1), image $(docker image inspect -f '{{.Size}}' "$IMAGE" | awk '{printf "%.1fG", $1 / 1e9}')"
check "what the build is made of was written down" facts
say "## once more, the build folder configured again"
in_volume 'rm app/out/switch-release/configure.sig'
build
check "a second build with nothing changed" [ "$last" = 0 ]
check "it compiled nothing: $(tail -n 1 "$LOGS/nro.log")" [ "$(counted nro | awk -F/ '{n = $2} END {print n + 0}')" -lt 10 ]
exit "$bad"

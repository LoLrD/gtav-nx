#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo "usage: tools/mac/console_build.sh use|gen" >&2
  echo "  use  the NRO with the PGO profile in pgo-inplace" >&2
  echo "  gen  the instrumented NRO that collects a new profile" >&2
  echo "  DRY_RUN=1    print the steps and the expected time, build nothing" >&2
  echo "  MAC=1        build the whole Mac app, not only the parts the NRO takes from it" >&2
  echo "  SHADERS=1|0  translate the shaders and build their cache anyway | take both as they are" >&2
  exit 2
}
KIND="${1:-}"
case "$KIND" in use) PGO=use ;; gen) PGO=generate ;; *) usage ;; esac

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
export HEAVY_LOCK_DIR="${HEAVY_LOCK_DIR:-$HOME/work/gtav/build.lock}" HEAVY_QUEUE_DIR="${HEAVY_QUEUE_DIR:-$HOME/work/gtav/build.queue}"
source "$ROOT/tools/mac/heavy_lock.sh"
export BUILD_DIR="$ROOT/app/out/switch-pgo-$KIND"
export CONFIGURE_ARGS="$(cat "$ROOT/tools/mac/switch_release.args") -DBANJO_PGO=$PGO"
LOGS="$ROOT/out/console_build"
BUILDS="$ROOT/out/console_builds"
TIMES="$BUILDS/timings.csv"
SUMS="$ROOT/out/deko3d_shaders"
PLAN=1
FULL=0
STEPS=()
USUAL=0
LONGEST=0
cd "$ROOT"

minutes() { if [ "$1" -lt 60 ]; then echo "$1 s"; else echo "$(( ($1 + 30) / 60 )) min"; fi; }

step() {
  local name="$1" start seconds code=0
  shift
  if [ "$PLAN" = 1 ]; then
    STEPS+=("$name")
    [ "${DRY_RUN:-0}" = 0 ] || echo "$name: $*" | cut -c1-160
    return 0
  fi
  start="$(date +%s)"
  nice -n 5 "$@" > "$LOGS/$name.log" 2>&1 || code=$?
  seconds=$(( $(date +%s) - start ))
  echo "$(date '+%F %H:%M'),$COMMIT,$KIND,$name,$seconds,$code" >> "$TIMES"
  if [ "$code" != 0 ]; then
    tail -n 20 "$LOGS/$name.log" | cut -c1-300 >&2
    echo "$name failed after $(minutes "$seconds"): $LOGS/$name.log" >&2
    exit "$code"
  fi
  echo "$name: $(minutes "$seconds")"
}

forecast() {
  local name builds usual longest
  for name in "${STEPS[@]}"; do
    builds=5
    case "$FULL $name" in "1 recomp" | "1 objects" | "1 nro") builds=1000 ;; esac
    read -r usual longest <<< "$(awk -F, -v kind="$KIND" -v step="$name" \
      '$4 == step && ($3 == kind || step !~ /^(recomp|objects|nro)$/) {print $5, $6}' "$TIMES" | tail -n "$builds" | sort -n \
      | awk '{most = $1} $2 == 0 {good[++n] = $1} END {if (NR) print (n ? good[int(n / 2) + 1] : most), most}')"
    if [ -z "$usual" ]; then
      echo "  $name: no past builds"
      continue
    fi
    [ "$builds" = 5 ] || usual="$longest"
    echo "  $name: usually $(minutes "$usual"), at most $(minutes "$longest")"
    USUAL=$((USUAL + usual))
    LONGEST=$((LONGEST + longest))
  done
  if [ "$FULL" = 1 ]; then
    echo "expected for a full build, by the longest past ones: $(minutes "$USUAL"), at most $(minutes "$LONGEST")"
  else
    echo "expected by the last 5 builds: $(minutes "$USUAL"), at most $(minutes "$LONGEST")"
  fi
}

tool_files() {
  python3 -W ignore - $(grep -oE 'tools/[a-z0-9_]+\.py' "$1" | sort -u) <<'PY'
import sys
from modulefinder import ModuleFinder

for path in sys.argv[1:]:
    finder = ModuleFinder(["tools"])
    finder.run_script(path)
    print("\n".join(module.__file__ for module in finder.modules.values() if module.__file__))
PY
}

shaders_inputs() {
  env | grep '^GTAV_' | sort || true
  ls -l out/renut_shader_dump/ | awk '{print $5, $NF}'
  cat app/out/mac/xenos_recomp/build/XenosRecomp/XenosRecomp app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h \
    tools/mac/switch_shaders.sh tools/pgr3_no_fallthrough_hashes.txt $(tool_files tools/mac/switch_shaders.sh | sort -u)
}

cache_inputs() {
  shaders_inputs
  cat shaders/gtav/* app/out/mac/renut_gpu/host_shaders/* tools/gtav_shader_cache.sh $(tool_files tools/gtav_shader_cache.sh | sort -u)
}

step_if_changed() {
  local name="$1" sum
  sum="$("$1_inputs" | shasum -a 256)"
  if [ "${SHADERS:-}" = 1 ] || { [ -z "${SHADERS:-}" ] && [ "$sum" != "$(cat "$SUMS/$name.sum" 2> /dev/null)" ]; }; then
    step "$@"
  fi
  [ "$PLAN" = 1 ] || echo "$sum" > "$SUMS/$name.sum"
}

drop_old_profile() {
  local profile built
  profile="$(git rev-parse HEAD:pgo-inplace)"
  built="$(cat "$BUILD_DIR/profile.tree" 2> /dev/null || git rev-parse "$(built_commit):pgo-inplace")"
  if [ "$profile" != "$built" ]; then
    FULL=1
    echo "a new PGO profile: every object is built again"
    [ "$PLAN" = 1 ] || find "$BUILD_DIR" -name '*.obj' -delete
  fi
  [ "$PLAN" = 1 ] || echo "$profile" > "$BUILD_DIR/profile.tree"
}

built_commit() { grep -a -o -m1 -E 'switch build [0-9a-f]+' "$BUILD_DIR/renut.nro" | sed 's/.* //'; }

build() {
  if [ "$PLAN" = 1 ] && [ ! -f "$BUILD_DIR/.ninja_log" ]; then
    FULL=1
    echo "no .ninja_log in $BUILD_DIR: every object is built again"
  fi
  if [ -f "$BUILD_DIR/renut.nro" ]; then
    step symbols tools/mac/switch_symbols.sh
    [ "$KIND" != use ] || drop_old_profile
  fi
  step codegen env -u BUILD_DIR JOBS=5 tools/mac/build_app.sh --target renut_codegen
  if [ "${MAC:-0}" = 1 ]; then
    step mac env -u BUILD_DIR JOBS=5 tools/mac/build_app.sh
  else
    step host env -u BUILD_DIR JOBS=5 tools/mac/build_app.sh --target renut_xenos_recomp \
      $(sed -n -E 's/^build (renut_gpu\/host_shaders\/[^ ]+) .*/\1/p' app/out/mac/build.ninja)
  fi
  step_if_changed shaders env -u BUILD_DIR tools/mac/switch_shaders.sh
  step_if_changed cache env -u BUILD_DIR JOBS=5 tools/mac/console.sh cache
  [ "$PLAN" = 1 ] || touch "$SUMS/deko3d_shaders.bin"
  step recomp env JOBS=5 tools/mac/build_switch.sh --target renut_recomp
  step objects env JOBS=2 OBJECTS_ONLY=1 tools/mac/build_switch.sh
  step link_symbols tools/mac/switch_symbols.sh built
  step nro env JOBS=2 tools/mac/build_switch.sh
}

[ -x app/out/mac/xenos_recomp/build/XenosRecomp/XenosRecomp ] || { echo "no Mac build in app/out/mac: run tools/mac/build_app.sh first" >&2; exit 1; }
mkdir -p "$LOGS" "$BUILDS"
[ -f "$TIMES" ] || echo "date,commit,kind,step,seconds,code" > "$TIMES"
build
forecast
[ "${DRY_RUN:-0}" = 0 ] || exit 0

heavy_lock "console_build $(basename "$ROOT") $KIND"
COMMIT="$(git rev-parse --short=8 HEAD)"
NAME="$(date +%F)-$COMMIT-$KIND"
[ -z "$(git status --porcelain --untracked-files=no)" ] || NAME="$NAME-dirty"
echo "$NAME: started $(date '+%H:%M'), ready about $(date -v+"$USUAL"S '+%H:%M'), $(date -v+"$LONGEST"S '+%H:%M') at the latest"
PLAN=0
build
if [ "$(git rev-parse --short=8 HEAD)" != "$COMMIT" ]; then
  NAME="$NAME-mixed"
  echo "HEAD moved from $COMMIT during the build: the NRO is of two commits" >&2
fi
mkdir -p "$BUILDS/$NAME"
cp -p "$BUILD_DIR/renut.nro" "$BUILD_DIR/renut.map" "$BUILD_DIR/renut.stripped.elf" "$BUILDS/$NAME/"
echo "NRO: $BUILDS/$NAME/renut.nro"

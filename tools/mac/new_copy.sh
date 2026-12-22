#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo "usage: tools/mac/new_copy.sh <folder> <branch> [start point]" >&2
  echo "  MAIN=<copy>  the built copy to take the ignored files and the generated tree from (default: this one)" >&2
  echo "  CODEGEN=0    stop after the generator build, before the generated tree" >&2
  exit 2
}
[ $# -ge 2 ] || usage

SELF="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)"
MAIN="$(cd "${MAIN:-$SELF}" && pwd -P)"
DEST="$1"
BRANCH="$2"
START="${3:-}"
[ ! -e "$DEST" ] || { echo "$DEST exists" >&2; exit 1; }

started=$SECONDS
mins() { echo "$(( (SECONDS - $1 + 30) / 60 )) min"; }

if git -C "$MAIN" show-ref --verify --quiet "refs/heads/$BRANCH"; then
  [ -z "$START" ] || { echo "branch $BRANCH exists: no start point" >&2; exit 1; }
  git -C "$MAIN" worktree add "$DEST" "$BRANCH"
else
  git -C "$MAIN" worktree add -b "$BRANCH" "$DEST" ${START:+"$START"}
fi
DEST="$(cd "$DEST" && pwd -P)"

ln -s "$(cd "$MAIN/app/assets" && pwd -P)" "$DEST/app/assets"
mkdir -p "$DEST/out"
for name in venv glslang renut_shader_dump deko3d_tools; do
  [ ! -e "$MAIN/out/$name" ] || ln -s "$(cd "$MAIN/out/$name" && pwd -P)" "$DEST/out/$name"
done
(cd "$MAIN" && git ls-files --others --ignored --exclude-standard sdk/thirdparty/FFmpeg) | while read -r path; do
  mkdir -p "$DEST/$(dirname "$path")"
  cp -p "$MAIN/$path" "$DEST/$path"
done
DXC=app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin
for part in bin lib; do
  mkdir -p "$DEST/$DXC/$part/arm64"
  for file in "$MAIN/$DXC/$part/arm64"/*; do
    ln -s "$(cd "$(dirname "$file")" && pwd -P)/$(basename "$file")" "$DEST/$DXC/$part/arm64/"
  done
done

PY="$MAIN/out/venv/bin/python"
export CODEGEN_CACHE="${CODEGEN_CACHE-$(cd "$MAIN/.." && pwd)/codegen-cache}"
if [ -f "$MAIN/app/generated/post_codegen.stamp" ] && [ -f "$DEST/tools/codegen_signature.py" ]; then
  cp -c -pR "$MAIN/app/generated" "$DEST/app/generated"
  for name in renut_image.bin leaf_live_out.json reg_liveness.json localize_index.json closure_left.json cpu_aggressive_proofs; do
    [ ! -e "$MAIN/out/$name" ] || cp -c -pR "$MAIN/out/$name" "$DEST/out/$name"
  done
  if "$PY" "$DEST/tools/codegen_signature.py" --same "$MAIN" "$DEST"; then
    echo "generated tree: taken from $MAIN"
  else
    rm "$DEST/app/generated/post_codegen.stamp"
    echo "generated tree: the inputs differ from $MAIN, the build brings it up to date"
  fi
else
  mkdir -p "$DEST/app/generated"
  [ ! -f "$MAIN/app/generated/codegen.partition.json" ] || cp -c -p "$MAIN/app/generated/codegen.partition.json" "$DEST/app/generated/"
  echo "generated tree: $MAIN has no processed tree with a stamp, the build generates it"
fi

step=$SECONDS
"$DEST/tools/mac/build_host.sh" > "$DEST/out/build_host.log" 2>&1 || { echo "generator build failed: $DEST/out/build_host.log" >&2; exit 1; }
echo "generator: $(mins "$step")"
if [ "${CODEGEN:-1}" != 0 ]; then
  step=$SECONDS
  if [ ! -f "$DEST/app/generated/rexglue.cmake" ]; then
    LOG="$DEST/out/codegen.log" "$DEST/tools/mac/codegen.sh" > /dev/null || { echo "codegen failed: $DEST/out/codegen.log" >&2; exit 1; }
  fi
  "$DEST/tools/mac/build_app.sh" --target renut_codegen > "$DEST/out/codegen_build.log" 2>&1 || {
    echo "codegen failed: $DEST/out/codegen_build.log" >&2
    exit 1
  }
  grep -h "^post_codegen: " "$DEST/out/codegen_build.log" | tail -n 1
  echo "codegen: $(mins "$step")"
fi
echo "$DEST ready in $(mins "$started"); next: tools/mac/build_app.sh"

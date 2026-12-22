#!/usr/bin/env bash
set -euo pipefail

usage() {
  echo "usage: tools/gtav_repack.sh <gtav-data> <new folder>" >&2
  echo "  JOBS=<n>  compression threads (default: every core)" >&2
  exit 2
}
[ $# -eq 2 ] || usage

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
IN="$(cd "$1" && pwd -P)"
OUT="$2"
IMAGE="$ROOT/out/renut_image.bin"
TOOL="$ROOT/out/gtav_repack"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN)}"
[ -f "$IMAGE" ] || { echo "$IMAGE is missing: build the game first (docs/building-gtav.md)" >&2; exit 1; }
[ -f "$IN/game/default.xex" ] || { echo "$IN is not the game folder of docs/building-gtav.md" >&2; exit 1; }

SRC="$ROOT/tools/gtav_repack.cpp"
if [ ! -x "$TOOL" ] || [ "$SRC" -nt "$TOOL" ] || [ "${BASH_SOURCE[0]}" -nt "$TOOL" ] ||
  [ "$ROOT/app/src/gtav/xmem_lzx.c" -nt "$TOOL" ]; then
  Z="$ROOT/app/thirdparty/reblue-XenosRecomp/thirdparty/zstd/lib"
  M="$ROOT/sdk/thirdparty/libmspack/libmspack/mspack"
  C="$ROOT/sdk/thirdparty/crypto"
  OBJ="$ROOT/out/gtav_repack_obj"
  rm -rf "$OBJ"
  mkdir -p "$OBJ"
  X="$ROOT/app/src/gtav"
  pids=()
  for f in "$Z"/common/*.c "$Z"/compress/*.c "$Z"/decompress/*.c "$X/xmem_lzx.c" "$C/rijndael-alg-fst.c"; do
    clang -O2 -DZSTD_DISABLE_ASM -c "$f" -I"$Z" -I"$M" -I"$C" -I"$X" -o "$OBJ/$(basename "$f" .c).o" &
    pids+=($!)
  done
  for p in "${pids[@]}"; do wait "$p"; done
  clang++ -O2 -std=c++20 -pthread "$SRC" "$OBJ"/*.o -I"$Z" -I"$C" -I"$X" -o "$TOOL"
fi

copy() {
  cp -c "$IN/$1" "$OUT/$1.part" 2> /dev/null || cp --reflink=auto "$IN/$1" "$OUT/$1.part" 2> /dev/null || cp "$IN/$1" "$OUT/$1.part"
}

started=$SECONDS
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd -P)"
(cd "$IN" && find game update user -type d) | while IFS= read -r dir; do mkdir -p "$OUT/$dir"; done
(cd "$IN" && find game update user -type f ! -name .DS_Store | sort) | while IFS= read -r file; do
  if [ -f "$OUT/$file" ] && [ ! "$OUT/$file" -ot "$IN/$file" ]; then
    continue
  fi
  case "$file" in
    update/update.rpf) copy "$file" ;;
    *.rpf)
      code=0
      "$TOOL" -j "$JOBS" "$IMAGE" "$IN/$file" "$OUT/$file.part" || code=$?
      if [ "$code" = 3 ]; then
        copy "$file"
      elif [ "$code" = 0 ]; then
        "$TOOL" -j "$JOBS" --verify "$IMAGE" "$IN/$file" "$OUT/$file.part"
      else
        echo "failed: $file" >&2
        exit 1
      fi
      ;;
    *) copy "$file" ;;
  esac
  mv "$OUT/$file.part" "$OUT/$file"
done
echo "$OUT ready in $(( (SECONDS - started + 30) / 60 )) min: $(du -sh "$OUT" | cut -f1)"

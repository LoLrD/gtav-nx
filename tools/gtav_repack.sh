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
[ ! -e "$OUT" ] || { echo "$OUT exists" >&2; exit 1; }

SRC="$ROOT/tools/gtav_repack.cpp"
if [ ! -x "$TOOL" ] || [ "$SRC" -nt "$TOOL" ] || [ "${BASH_SOURCE[0]}" -nt "$TOOL" ]; then
  Z="$ROOT/app/thirdparty/reblue-XenosRecomp/thirdparty/zstd/lib"
  M="$ROOT/sdk/thirdparty/libmspack/libmspack/mspack"
  C="$ROOT/sdk/thirdparty/crypto"
  OBJ="$ROOT/out/gtav_repack_obj"
  rm -rf "$OBJ"
  mkdir -p "$OBJ"
  perl -0pe 's/\(lzx->block_type == LZX_BLOCKTYPE_UNCOMPRESSED\) &&\s*\(lzx->block_length & 1\)/0/' "$M/lzxd.c" \
    > "$OBJ/lzxd_xmem.c"
  grep -q "if (0)" "$OBJ/lzxd_xmem.c" || { echo "libmspack's lzxd.c changed: XMem's odd uncompressed blocks" >&2; exit 1; }
  pids=()
  for f in "$Z"/common/*.c "$Z"/compress/*.c "$Z"/decompress/*.c "$OBJ/lzxd_xmem.c" "$C/rijndael-alg-fst.c"; do
    clang -O2 -DZSTD_DISABLE_ASM -c "$f" -I"$Z" -I"$M" -I"$C" -o "$OBJ/$(basename "$f" .c).o" &
    pids+=($!)
  done
  for p in "${pids[@]}"; do wait "$p"; done
  clang++ -O2 -std=c++20 -pthread "$SRC" "$OBJ"/*.o -I"$Z" -I"$M" -I"$C" -o "$TOOL"
fi

copy() {
  cp -c "$1" "$2" 2> /dev/null || cp --reflink=auto "$1" "$2" 2> /dev/null || cp "$1" "$2"
}

started=$SECONDS
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd -P)"
(cd "$IN" && find . -type d) | while IFS= read -r dir; do mkdir -p "$OUT/$dir"; done
(cd "$IN" && find . -type f ! -name .DS_Store | sort) | while IFS= read -r file; do
  case "$file" in
    *.rpf)
      code=0
      "$TOOL" -j "$JOBS" "$IMAGE" "$IN/$file" "$OUT/$file" || code=$?
      if [ "$code" = 3 ]; then
        copy "$IN/$file" "$OUT/$file"
      elif [ "$code" = 0 ]; then
        "$TOOL" -j "$JOBS" --verify "$IMAGE" "$IN/$file" "$OUT/$file"
      else
        echo "failed: $file" >&2
        exit 1
      fi
      ;;
    *) copy "$IN/$file" "$OUT/$file" ;;
  esac
done
echo "$OUT ready in $(( (SECONDS - started + 30) / 60 )) min: $(du -sh "$OUT" | cut -f1)"

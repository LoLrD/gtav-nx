if [ "${SHADER_CACHE:-1}" != 0 ]; then
  export BANJO_SHADER_CACHE="${BANJO_SHADER_CACHE:-$(cd "$ROOT/.." && pwd)/shader-cache}"
  export BANJO_DXC_CACHE="$BANJO_SHADER_CACHE/dxc"
  BANJO_DXC_CACHE_ID="$(cd "$ROOT/app/thirdparty/reblue-XenosRecomp" \
    && cat thirdparty/dxc-bin/lib/arm64/libdxcompiler.dylib XenosRecomp/dxc_compiler.cpp XenosRecomp/CMakeLists.txt \
    | shasum -a 256 | cut -c1-32)"
  export BANJO_DXC_CACHE_ID
  mkdir -p "$BANJO_SHADER_CACHE"
  find "$BANJO_SHADER_CACHE" -type f -mtime +14 -delete
fi

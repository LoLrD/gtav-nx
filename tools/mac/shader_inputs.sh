SHADER_WORK="$ROOT/out/deko3d_shaders"
MAC_BUILD="${MAC_BUILD:-$ROOT/app/out/mac}"

tool_files() {
  (cd "$ROOT" && python3 -W ignore - $(grep -oE 'tools/[a-z0-9_]+\.py' "$1" | sort -u)) <<'PY'
import sys
from modulefinder import ModuleFinder

for path in sys.argv[1:]:
    finder = ModuleFinder(["tools"])
    finder.run_script(path)
    print("\n".join(module.__file__ for module in finder.modules.values() if module.__file__))
PY
}

shaders_inputs() {
  (
    cd "$ROOT"
    env | grep '^GTAV_' | sort || true
    sed -n '/^rm -rf/,/renut_switch_shader_cache/p' tools/mac/switch_shaders.sh
    ls -l out/renut_shader_dump/ | awk '{print $5, $NF}'
    cat "$MAC_BUILD/xenos_recomp/build/XenosRecomp/XenosRecomp" app/thirdparty/reblue-XenosRecomp/XenosRecomp/shader_common.h \
      out/deko3d_tools/spirv-cross-build/spirv-cross out/deko3d_tools/uam-build/uam tools/pgr3_no_fallthrough_hashes.txt $(tool_files tools/mac/switch_shaders.sh | sort -u)
  )
}

cache_inputs() {
  [ -s "$SHADER_WORK/shader_cache_deko3d.cpp" ] || return 0
  (
    cd "$ROOT"
    env | grep '^GTAV_' | sort || true
    sed "s#$ROOT/##g" "$SHADER_WORK/shader_cache_deko3d.cpp"
    (cd "$SHADER_WORK/glsl_opt" && ls && find . -type f | sort | xargs cat)
    cat shaders/gtav/* "$MAC_BUILD"/renut_gpu/host_shaders/* out/deko3d_tools/uam-build/uam \
      tools/gtav_shader_cache.sh $(tool_files tools/gtav_shader_cache.sh | sort -u)
  )
}

inputs_sum() { "$1_inputs" | shasum -a 256; }

shader_outputs() {
  case "$1" in
    shaders) echo "$ROOT/app/out/renut_switch/deko3d_glsl.bin $ROOT/app/out/renut_switch/shader_cache_switch.cpp $SHADER_WORK/shader_cache_deko3d.cpp" ;;
    cache) echo "$SHADER_WORK/deko3d_shaders.bin" ;;
  esac
}

up_to_date() {
  local file
  for file in $(shader_outputs "$1"); do [ -s "$file" ] || return 1; done
  [ "$2" = "$(cat "$SHADER_WORK/$1.sum" 2> /dev/null)" ]
}

made_from() { mkdir -p "$SHADER_WORK" && echo "$2" > "$SHADER_WORK/$1.sum"; }

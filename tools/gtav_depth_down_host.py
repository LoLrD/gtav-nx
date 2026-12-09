#!/usr/bin/env python3
import argparse
import os
import re

SCALE = 'min(g_ResolutionScale, 1.0)'
VERTEX_SHADER = 'vs_363edd0e5f280657.hlsl'
VERTEX_FIND = 'r0.xyzw = srcTextureSize.zzww * c251.yxxy + r0.xxyy;'
VERTEX_REPLACE = f'r0.xyzw = srcTextureSize.zzww / {SCALE} * c251.yxxy + r0.xxyy;'
TILE_SHADER = 'ps_d258ebe32001470c.hlsl'
TILE_RE = re.compile(r'(tfetch2D\(GBufferTextureSampler(?:2|Depth)Global_Texture2DDescriptorIndex, [^,]+, [^,]+, )'
                     r'(float2\(1, 1\))')
TILE_TAPS = 8
MIN_DEPTH_SHADERS = ('ps_c6c871f6e0dfb5e0.hlsl', 'ps_f2abd2b529eed9e2.hlsl')
TEXEL_RE = re.compile(r'globalScreenSize\.([zw]+)\b')
SIZE_RE = re.compile(r'globalScreenSize\.[xyzw]*[xy]')
MIN_DEPTH_TEXELS = 3


def load(folder, name):
    path = os.path.join(folder, name)
    return path, open(path, encoding='utf-8').read()


def save(path, text):
    open(path, 'w', encoding='utf-8', newline='\n').write(text)


def main():
    ap = argparse.ArgumentParser(description="GTA V: the depth reductions' 2x2 taps in host texels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    path, text = load(folder, VERTEX_SHADER)
    if text.count(VERTEX_FIND) != 1:
        raise SystemExit(f'gtav_depth_down_host: {VERTEX_SHADER}: {text.count(VERTEX_FIND)} matches of {VERTEX_FIND!r}')
    save(path, text.replace(VERTEX_FIND, VERTEX_REPLACE))
    path, text = load(folder, TILE_SHADER)
    text, count = TILE_RE.subn(rf'\1\2 / {SCALE}', text)
    if count != TILE_TAPS:
        raise SystemExit(f'gtav_depth_down_host: {TILE_SHADER}: {count} taps, {TILE_TAPS} expected')
    save(path, text)
    for name in MIN_DEPTH_SHADERS:
        path, text = load(folder, name)
        if SIZE_RE.search(text):
            raise SystemExit(f'gtav_depth_down_host: {name}: reads the screen size')
        text, count = TEXEL_RE.subn(rf'(globalScreenSize / {SCALE}).\1', text)
        if count != MIN_DEPTH_TEXELS:
            raise SystemExit(f'gtav_depth_down_host: {name}: {count} texel steps, {MIN_DEPTH_TEXELS} expected')
        save(path, text)
    print(f'gtav_depth_down_host: {2 + len(MIN_DEPTH_SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

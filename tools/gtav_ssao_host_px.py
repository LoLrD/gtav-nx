#!/usr/bin/env python3
import argparse
import os
import re

SCALE = 'min(g_ResolutionScale, 1.0)'
VERTEX_SHADERS = {
    'vs_cd16c0b6a2b2fdfd.hlsl': (1, 1),
    'vs_7ff6b6b9e07e51be.hlsl': (3, 0),
    'vs_965464902974f24b.hlsl': (3, 0),
}
PIXEL_SHADER = 'ps_680e20a08e97cacb.hlsl'
NORMAL_FIND = 'r4.z = ps;\n\tr0.x = dot(r4.zxy, r4.zxy);'
NORMAL_REPLACE = f'r4.z = ps / {SCALE};\n\tr0.x = dot(r4.zxy, r4.zxy);'
TEXEL_RE = re.compile(r'globalScreenSize\.([zw]+)\b')
SIZE_RE = re.compile(r'globalScreenSize\.xy\b')


def rewrite(folder, name, find, replace, expected):
    path = os.path.join(folder, name)
    text = open(path, encoding='utf-8').read()
    text, count = find.subn(replace, text) if hasattr(find, 'subn') else (text.replace(find, replace), text.count(find))
    if count != expected:
        raise SystemExit(f'gtav_ssao_host_px: {name}: {count} matches, {expected} expected')
    open(path, 'w', encoding='utf-8', newline='\n').write(text)


def main():
    ap = argparse.ArgumentParser(description="GTA V: the ambient occlusion pass and its blur step by the host's texels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name, (texels, sizes) in VERTEX_SHADERS.items():
        rewrite(folder, name, TEXEL_RE, rf'(globalScreenSize / {SCALE}).\1', texels)
        rewrite(folder, name, SIZE_RE, f'(globalScreenSize * {SCALE}).xy', sizes)
    rewrite(folder, PIXEL_SHADER, NORMAL_FIND, NORMAL_REPLACE, 1)
    print(f'gtav_ssao_host_px: {len(VERTEX_SHADERS) + 1} shaders rewritten')


if __name__ == '__main__':
    main()

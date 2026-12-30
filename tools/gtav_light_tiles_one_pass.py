#!/usr/bin/env python3
import argparse
import os
import re

VERTEX_SHADERS = ('vs_a7cd78e8d976a655.hlsl', 'vs_138734c4a75e5b1a.hlsl')
VERTEX_RULES = (
    ('r1.x = r1.z >= tiledPenumbraOffsetValue.x;', 'const float shadowEdge = r1.z >= tiledPenumbraOffsetValue.x;\n\tr1.x = 1.0;'),
    ('r0.zw = r1.yz > c251.xy;', 'r0.zw = 1.0;'),
    ('oTexCoord0.z = 0.0;', 'oTexCoord0.z = shadowEdge;'),
)
PIXEL_SHADERS = {
    'ps_cdf6f8afe6b027df.hlsl': (('r12.yzw', 'r7.www', 3), ('r1.yzw', 'r6.yyy', 3)),
    'ps_effde92f7fdd7ee4.hlsl': (('r8.xyzw', 'r2.yyyy', 4), ('r11.xyzw', 'r7.wwww', 4)),
}


def rewrite_vertex(name, text):
    for find, replace in VERTEX_RULES:
        if text.count(find) != 1:
            raise SystemExit(f'gtav_light_tiles_one_pass: {name}: {text.count(find)} matches of {find!r}')
        text = text.replace(find, replace)
    return text


def rewrite_pixel(name, text, groups):
    for taps, center, count in groups:
        register = taps.split('.')[0]
        run = re.compile(rf'(?:\t{register}\.[xyzw] = tfetch2D\([^;\n]*float2\(-?[12], -?[012]\)[^;\n]*;\n|'
                         rf'\t{register}\.[xyzw] = tfetch2D\([^;\n]*float2\(0, 1\)[^;\n]*;\n){{{count}}}')
        found = run.findall(text)
        if len(found) != 1:
            raise SystemExit(f'gtav_light_tiles_one_pass: {name}: {len(found)} runs of {count} taps into {taps}')
        text = text.replace(found[0], f'\t{taps} = {center};\n\t[branch] if (iTexCoord0.z > 0.5) {{\n{found[0]}\t}}\n')
    return text


def main():
    ap = argparse.ArgumentParser(description='GTA V: one sun pass for every light tile, the shadow smoothed where a tile has its edge')
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in (*VERTEX_SHADERS, *PIXEL_SHADERS):
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text = rewrite_pixel(name, text, PIXEL_SHADERS[name]) if name in PIXEL_SHADERS else rewrite_vertex(name, text)
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_light_tiles_one_pass: {len(VERTEX_SHADERS) + len(PIXEL_SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

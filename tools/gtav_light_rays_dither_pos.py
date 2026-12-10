#!/usr/bin/env python3
import argparse
import os

SHADERS = ('ps_2d893b405723da18.hlsl', 'ps_9a45e746fe9c213c.hlsl')
POSITION = 'float4 r2 = float4((iPos.xy / g_ResolutionScale - 0.5 - g_PixelOrigin)'
FIND = 'r2.yz = abs(r2.xy) * c255.xx;'
REPLACE = 'r2.yz = abs(banjoCheckerPos(iPos.xy)) * c255.xx;'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the light rays' step dither per host pixel")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in SHADERS:
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        if text.count(POSITION) != 1 or text.count(FIND) != 1 or text.index(FIND) < text.index(POSITION):
            raise SystemExit(f'gtav_light_rays_dither_pos: {name}: not the expected pixel position dither')
        open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_light_rays_dither_pos: {", ".join(SHADERS)} rewritten')


if __name__ == '__main__':
    main()

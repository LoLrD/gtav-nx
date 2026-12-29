#!/usr/bin/env python3
import argparse
import os

from gtav_cable_min_px import SHADER as CABLE
from gtav_depth_down_host import VERTEX_SHADER as DEPTH_DOWN
from gtav_golf_trail_min_px import SHADERS as GOLF_TRAIL
from gtav_light_tiles_one_pass import VERTEX_SHADERS as LIGHT_TILES
from gtav_precip_min_px import SHADER as PRECIPITATION
from gtav_ssao_host_px import VERTEX_SHADERS

SHADERS = ('vs_331009f785d2563b.hlsl', 'vs_651f221ea3df0269.hlsl')
FIND = 'ps = GeneralParams1.x * r0.y;'
REPLACE = 'ps = GeneralParams1.x / min(g_ResolutionScale, 1.0) * r0.y;'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the distant lights' smallest sprite size in host pixels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    keep = set(SHADERS) | {PRECIPITATION, CABLE, DEPTH_DOWN} | set(VERTEX_SHADERS) | set(GOLF_TRAIL) | set(LIGHT_TILES)
    for name in os.listdir(folder):
        if name.startswith('vs_') and name not in keep:
            os.remove(os.path.join(folder, name))
    for shader in SHADERS:
        path = os.path.join(folder, shader)
        text = open(path, encoding='utf-8').read()
        count = text.count(FIND)
        if count != 1:
            raise SystemExit(f'gtav_light_sprite_min_px: {shader}: {count} matches of {FIND!r}')
        open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_light_sprite_min_px: {", ".join(SHADERS)} rewritten')


if __name__ == '__main__':
    main()

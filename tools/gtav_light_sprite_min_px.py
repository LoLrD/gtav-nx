#!/usr/bin/env python3
import argparse
import os

from gtav_precip_min_px import SHADER as PRECIPITATION
from gtav_ssao_host_px import VERTEX_SHADERS

SHADER = 'vs_331009f785d2563b.hlsl'
FIND = 'ps = GeneralParams1.x * r0.y;'
REPLACE = 'ps = GeneralParams1.x / min(g_ResolutionScale, 1.0) * r0.y;'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the distant lights' smallest sprite size in host pixels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in os.listdir(folder):
        if name.startswith('vs_') and name not in (SHADER, PRECIPITATION) and name not in VERTEX_SHADERS:
            os.remove(os.path.join(folder, name))
    path = os.path.join(folder, SHADER)
    text = open(path, encoding='utf-8').read()
    count = text.count(FIND)
    if count != 1:
        raise SystemExit(f'gtav_light_sprite_min_px: {SHADER}: {count} matches of {FIND!r}')
    open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_light_sprite_min_px: {SHADER} rewritten')


if __name__ == '__main__':
    main()

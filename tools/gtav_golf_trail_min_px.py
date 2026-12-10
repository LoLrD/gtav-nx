#!/usr/bin/env python3
import argparse
import os

SHADERS = ('vs_d54231bef265e027.hlsl', 'vs_f43e9c0cd740cb49.hlsl')
FIND = 'ps = params(0).x * r0.y;'
REPLACE = 'ps = params(0).x * min(g_ResolutionScale, 1.0) * r0.y;'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the golf ball trail's width and smallest width in host pixels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in SHADERS:
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        count = text.count(FIND)
        if count != 1:
            raise SystemExit(f'gtav_golf_trail_min_px: {name}: {count} matches of {FIND!r}')
        open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_golf_trail_min_px: {", ".join(SHADERS)} rewritten')


if __name__ == '__main__':
    main()

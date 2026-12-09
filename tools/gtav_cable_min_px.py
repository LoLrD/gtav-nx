#!/usr/bin/env python3
import argparse
import os

SHADER = 'vs_aebb8e2a7da8c793.hlsl'
FIND = 'r5.yw = r4.xy * gCableParams(0).xx;'
REPLACE = 'r5.yw = r4.xy * (gCableParams(0).xx * min(g_ResolutionScale, 1.0));'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the cables' width and smallest width in host pixels")
    ap.add_argument('folder')
    path = os.path.join(ap.parse_args().folder, SHADER)
    text = open(path, encoding='utf-8').read()
    count = text.count(FIND)
    if count != 1:
        raise SystemExit(f'gtav_cable_min_px: {SHADER}: {count} matches of {FIND!r}')
    open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_cable_min_px: {SHADER} rewritten')


if __name__ == '__main__':
    main()

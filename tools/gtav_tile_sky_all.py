#!/usr/bin/env python3
import argparse
import os

SHADER = 'ps_d258ebe32001470c.hlsl'
FIND = 'r0.w = c255.w >= r0.x;'
REPLACE = 'r0.w = 1.0;'


def main():
    ap = argparse.ArgumentParser(description='GTA V lighting tiles: no tile taken for sky by its four depth samples')
    ap.add_argument('folder')
    path = os.path.join(ap.parse_args().folder, SHADER)
    text = open(path, encoding='utf-8').read()
    count = text.count(FIND)
    if count != 1:
        raise SystemExit(f'gtav_tile_sky_all: {SHADER}: {count} matches of {FIND!r}')
    open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_tile_sky_all: {SHADER} rewritten')


if __name__ == '__main__':
    main()

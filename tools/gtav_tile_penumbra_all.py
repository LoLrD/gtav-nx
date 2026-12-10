#!/usr/bin/env python3
import argparse
import os

SHADER = 'ps_d258ebe32001470c.hlsl'
RULES = (
    ('r0.y = select(r0.y > 0.0, c255.x, c255.y);', 'r0.y = c255.x;'),
    ('oC0.z = select(r0.w > 0.0, r1.x, c255.z);', 'oC0.z = select(r0.w > 0.0, max(r1.x, 0.0625), c255.z);'),
)


def main():
    ap = argparse.ArgumentParser(description='GTA V lighting tiles: the penumbra flag on every non-sky tile')
    ap.add_argument('folder')
    path = os.path.join(ap.parse_args().folder, SHADER)
    text = open(path, encoding='utf-8').read()
    for find, replace in RULES:
        count = text.count(find)
        if count != 1:
            raise SystemExit(f'gtav_tile_penumbra_all: {SHADER}: {count} matches of {find!r}')
        text = text.replace(find, replace)
    open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_tile_penumbra_all: {SHADER} rewritten')


if __name__ == '__main__':
    main()

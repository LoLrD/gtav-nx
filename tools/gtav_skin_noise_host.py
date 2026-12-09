#!/usr/bin/env python3
import argparse
import os

SHADERS = ('ps_1a4a7db0275e9875.hlsl', 'ps_653d8640a327aa25.hlsl', 'ps_34bf375754eb5207.hlsl', 'ps_e1377c176baac2cc.hlsl')
FIND = '(deferredLightScreenSize.xy * c251.zw)'
REPLACE = '(deferredLightScreenSize.xy * min(g_ResolutionScale, 1.0) * c251.zw)'


def main():
    ap = argparse.ArgumentParser(description="GTA V: the skin passes' per-pixel kernel rotation by host pixels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in SHADERS:
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        count = text.count(FIND)
        if count != 1:
            raise SystemExit(f'gtav_skin_noise_host: {name}: {count} matches of {FIND!r}')
        open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, REPLACE))
    print(f'gtav_skin_noise_host: {len(SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

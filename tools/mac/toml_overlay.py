#!/usr/bin/env python3
import argparse
import os
import sys
import tomllib

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from make_katamari_tomls import apply  # noqa: E402


def overlay_keys(path):
    keys = {}
    for line in open(path, encoding='utf-8').read().splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        key, value = line.split('=', 1)
        keys[key.strip()] = value.strip()
    return keys


def main():
    ap = argparse.ArgumentParser(description="Set an overlay's top-level keys in a player toml: in place, or above its first table")
    ap.add_argument('player')
    ap.add_argument('overlay')
    ap.add_argument('out')
    a = ap.parse_args()
    text = open(a.player, encoding='utf-8').read() if os.path.exists(a.player) else ''
    text = apply(text, overlay_keys(a.overlay))
    tomllib.loads(text)
    open(a.out, 'w', encoding='utf-8', newline='\n').write(text)


if __name__ == '__main__':
    main()

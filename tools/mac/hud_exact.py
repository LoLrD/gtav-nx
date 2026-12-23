#!/usr/bin/env python3
import argparse
import pathlib
import re

import numpy as np
from PIL import Image

from captures import Captures


def load(captures, name, width, height):
    return np.frombuffer(captures.read(name), np.uint8).reshape(height, width, 4).astype(np.int32)


def composed(before, layer):
    return np.minimum(255, layer[..., :3] + (before * (255 - layer[..., 3:4]) + 127) // 255)


def main():
    ap = argparse.ArgumentParser(description='The picture before the interface with the layer over it, against the '
                                             'finished picture (gtav_lsfg_hud_take)')
    ap.add_argument('folder', type=pathlib.Path)
    ap.add_argument('--exact', type=int, default=2, help='levels of 255 that rounding may leave')
    ap.add_argument('--sheet', type=pathlib.Path, help='write before, layer, finished and the difference here')
    a = ap.parse_args()
    captures = Captures(a.folder)
    takes = sorted(int(m[1]) for name in captures.files if (m := re.fullmatch(r'hud_(\d+)_size\.txt', name)))
    rows = []
    for take in takes:
        width, height, state = captures.read(f'hud_{take}_size.txt').decode().split()
        width, height = int(width), int(height)
        before = load(captures, f'hud_{take}_before.bgra', width, height)[..., 2::-1]
        after = load(captures, f'hud_{take}_after.bgra', width, height)[..., 2::-1]
        layer = load(captures, f'hud_{take}_layer.rgba', width, height)
        off = np.abs(composed(before, layer) - after).max(axis=2)
        covered = (layer.max(axis=2) > 0).mean() * 100
        bad = np.argwhere(off > a.exact)
        where = ''
        if len(bad):
            (y0, x0), (y1, x1) = bad.min(axis=0), bad.max(axis=0)
            where = f', in ({x0},{y0})-({x1},{y1})'
        print(f'take {take}: {width}x{height} {state}, layer over {covered:.1f} % of the picture, largest difference '
              f'{off.max()}, {len(bad)} texels over {a.exact}{where}')
        for shown in (n for n in captures.files if n.startswith(f'hud_{take}_shown.')):
            picture = load(captures, shown, width, height)[..., :3]
            picture = picture if shown.endswith('.rgba') else picture[..., ::-1]
            solid = layer[..., 3] == 255
            apart = np.abs(picture - layer[..., :3]).max(axis=2)[solid]
            print(f'  the generated frame as shown: {solid.sum()} texels under solid interface, largest difference from '
                  f'the layer {apart.max() if len(apart) else 0}')
        if a.sheet:
            shown = [before, layer[..., :3], after, np.minimum(255, off[..., None].repeat(3, axis=2) * 16)]
            rows.append(np.concatenate([p[::2, ::2] for p in shown], axis=1))
    if rows:
        width = min(r.shape[1] for r in rows)
        Image.fromarray(np.concatenate([r[:, :width] for r in rows]).astype(np.uint8)).save(a.sheet)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import collections
import pathlib

import numpy as np


def frames(path):
    width, height = map(int, path.with_suffix('.txt').read_text().split()[:2])
    return np.fromfile(path, np.uint8).reshape(-1, height, width, 4)[..., :3].astype(np.int16)


def difference(a, b):
    best = None
    for x in a:
        for y in b:
            d = np.abs(x - y).max(axis=2)
            found = (int((d > 0).sum()), int(d.max()))
            best = found if best is None or found < best else best
    return best


def main():
    ap = argparse.ArgumentParser(description='Clips of one frozen moment, the variants against the first: the pixels that '
                                             'differ and the largest difference (the closest pair of frames)')
    ap.add_argument('folder', type=pathlib.Path)
    ap.add_argument('--base', default='off1')
    args = ap.parse_args()
    moments = collections.defaultdict(dict)
    for path in sorted(args.folder.glob('clip_*.rgba')):
        moment, variant = path.stem[len('clip_'):].rsplit('_', 1)
        moments[moment][variant] = path
    for moment, variants in moments.items():
        base = frames(variants[args.base])
        own = difference(base[:1], base[1:]) if len(base) > 1 else (0, 0)
        row = [f'{args.base} itself {own[0]}/{own[1]}']
        row += [f'{v} {n}/{m}' for v, p in variants.items() if v != args.base for n, m in [difference(base, frames(p))]]
        print(f'{moment:10} ' + '  '.join(row))


if __name__ == '__main__':
    main()

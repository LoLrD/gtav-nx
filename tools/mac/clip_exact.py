#!/usr/bin/env python3
import argparse
import collections
import pathlib

import numpy as np

COARSE = 8


def frames(path):
    width, height = map(int, path.with_suffix('.txt').read_text().split()[:2])
    return np.fromfile(path, np.uint8).reshape(-1, height, width, 4)[..., :3]


def difference(a, b):
    d = np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2)
    return int((d > 0).sum()), int(d.max())


def nearest(frame, base):
    small = frame[::COARSE, ::COARSE].astype(np.int16)
    order = np.argsort([np.abs(small - b[::COARSE, ::COARSE]).sum() for b in base])
    return min(difference(frame, base[i]) for i in order[:3])


def compare(variant, base):
    known = {b.tobytes() for b in base}
    rest = [nearest(f, base) for f in variant if f.tobytes() not in known]
    worst = max(rest, default=(0, 0))
    return f'{len(variant) - len(rest)}/{len(variant)} same, worst {worst[0]} px by {worst[1]}'


def main():
    ap = argparse.ArgumentParser(description='Clips of one frozen moment: how many frames of each variant are in the base '
                                             'variant bit for bit, and the pixels in which the worst of the rest differs '
                                             'from its nearest base frame')
    ap.add_argument('folder', type=pathlib.Path)
    ap.add_argument('--base', default='off1')
    args = ap.parse_args()
    moments = collections.defaultdict(dict)
    for path in sorted(args.folder.glob('clip_*.rgba'), key=lambda p: p.stat().st_mtime):
        moment, variant = path.stem[len('clip_'):].rsplit('_', 1)
        moments[moment][variant] = path
    for moment, variants in moments.items():
        base = frames(variants[args.base])
        print(f'{moment:10} ' + '; '.join(f'{v}: {compare(frames(p), base)}'
                                          for v, p in variants.items() if v != args.base))


if __name__ == '__main__':
    main()

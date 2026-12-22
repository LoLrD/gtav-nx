#!/usr/bin/env python3
import argparse
import collections
import pathlib

import numpy as np

COARSE = 8
MOVED = 0.2
SHORT = 4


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


def turns(clip):
    steps = [difference(a, b)[0] for a, b in zip(clip, clip[1:])]
    moved = [s for s in steps if s > clip[0].shape[0] * clip[0].shape[1] * MOVED]
    return f'{len(moved)} of {len(steps)} steps move the picture' + (f', the least by {min(moved)} px' if moved else '')


def main():
    ap = argparse.ArgumentParser(description='Clips of one frozen moment or of one turn of the camera: how many frames of '
                                             'each variant are bit for bit in the clips with the keys off (off*; each of '
                                             'those against the others is the noise of the scene itself), and the pixels '
                                             'in which the worst of the rest differs from its nearest frame')
    ap.add_argument('folder', type=pathlib.Path)
    args = ap.parse_args()
    moments = collections.defaultdict(dict)
    for path in sorted(args.folder.glob('clip_*.rgba'), key=lambda p: p.stat().st_mtime):
        moment, variant = path.stem[len('clip_'):].rsplit('_', 1)
        moments[moment][variant] = path
    for moment, variants in moments.items():
        off = [v for v in variants if v.startswith('off')]
        if len(off) < 2:
            continue
        clips = {v: frames(p) for v, p in variants.items()}
        lines = []
        for v, clip in clips.items():
            base = [f for o in off if o != v for f in clips[o]]
            lines.append(f'{v}: {compare(clip, base)}')
        print(f'{moment:10} ' + '; '.join(lines))
        if len(clips[off[0]]) > SHORT:
            print(f'{"":10} ' + '; '.join(f'{v}: {turns(c)}' for v, c in clips.items()))


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import collections
import pathlib

import numpy as np

COARSE = 8
SHORT = 4
BLOCK = 40
FLAT = 3
LEAST = 2
LATE = 0.3


def frames(path, skip):
    width, height = map(int, path.with_suffix('.txt').read_text().split()[:2])
    clip = np.fromfile(path, np.uint8).reshape(-1, height, width, 4)[..., :3]
    if skip:
        left, top, right, bottom = skip
        clip[:, top:bottom, left:right] = 0
    return clip


def difference(a, b):
    d = np.abs(a.astype(np.int16) - b.astype(np.int16)).max(axis=2)
    return int((d > 0).sum()), int(d.max())


def nearest(frame, base):
    small = frame[::COARSE, ::COARSE].astype(np.int16)
    order = np.argsort([np.abs(small - b[::COARSE, ::COARSE]).sum() for b in base])
    return min((base[i] for i in order[:3]), key=lambda b: difference(frame, b))


def compare(variant, base, by_itself):
    known = {b.tobytes() for b in base}
    rest = [(f, nearest(f, base)) for f in variant if f.tobytes() not in known]
    text = f'{len(variant) - len(rest)}/{len(variant)} same'
    if not rest:
        return text
    frame, other = max(rest, key=lambda pair: difference(*pair))
    pixels, levels = difference(frame, other)
    ys, xs = np.nonzero((frame != other).any(axis=2))
    text += f', worst {pixels} px by {levels} in x {xs.min()}-{xs.max()} y {ys.min()}-{ys.max()}'
    if by_itself is not None:
        text += f', {int(((frame != other).any(axis=2) & ~by_itself).sum())} px where the scene never changed by itself'
    return text


def blocks(picture):
    height, width = picture.shape
    return picture.reshape(height // BLOCK, BLOCK, width // BLOCK, BLOCK)


def detail(frame):
    return 100 * float((blocks(frame.mean(axis=2)).std(axis=(1, 3)) > FLAT).mean())


def turns(clip):
    change = np.stack([blocks(np.abs(b.astype(np.int16) - a.astype(np.int16)).mean(axis=2)).mean(axis=(1, 3))
                       for a, b in zip(clip, clip[1:])])
    whole = change.mean(axis=(1, 2))
    quiet = max(3 * float(np.median(whole)), 0.5)
    steps = [i for i in range(1, len(whole) - 1) if whole[i] > quiet and whole[i] > 2 * whole[i - 1]]
    rest = [i for i in range(len(whole)) if i not in steps and i - 1 not in steps]
    if not steps or not rest:
        return f'{len(steps)} steps: nothing to tell'
    noise = np.percentile(change[rest], 95, axis=0)
    moved = late = 0
    for i in steps:
        most = np.maximum(change[i], change[i + 1])
        moves = most > np.maximum(3 * noise, LEAST)
        moved += int(moves.sum())
        late += int((moves & (change[i + 1] > 1.5 * noise + LATE * most)).sum())
    return f'{len(steps)} steps move {moved} blocks, {late} of them still change a frame later'


def main():
    ap = argparse.ArgumentParser(description='Clips of one frozen moment or of one turn of the camera: how many frames of '
                                             'each variant are bit for bit in the clips with the keys off (off*; each of '
                                             'those against the others is the noise of the scene itself), and the pixels '
                                             'in which the worst of the rest differs from its nearest frame. A turn: '
                                             'also how many blocks of the picture still change in the frame after a step '
                                             'of the camera, as anything one frame old would. The first line says how '
                                             'much of the picture has something in it: a black or foggy one proves nothing')
    ap.add_argument('folder', type=pathlib.Path)
    ap.add_argument('--skip', type=int, nargs=4, metavar=('LEFT', 'TOP', 'RIGHT', 'BOTTOM'),
                    help='a part of the picture to leave out: 60 550 250 680 is the radar, which flashes by itself while '
                         'the player is wanted')
    args = ap.parse_args()
    moments = collections.defaultdict(dict)
    for path in sorted(args.folder.glob('clip_*.rgba'), key=lambda p: p.stat().st_mtime):
        moment, variant = path.stem[len('clip_'):].rsplit('_', 1)
        moments[moment][variant] = path
    for moment, variants in moments.items():
        off = [v for v in variants if v.startswith('off')]
        if len(off) < 2:
            continue
        clips = {v: frames(p, args.skip) for v, p in variants.items()}
        still = len(clips[off[0]]) <= SHORT
        first = clips[off[0]][0]
        print(f'{moment:10} {detail(first):.0f} % of the picture has detail')
        by_itself = np.any([(f != first).any(axis=2) for o in off for f in clips[o]], axis=0) if still else None
        for v, clip in clips.items():
            base = [f for o in off if o != v for f in clips[o]]
            print(f'{moment:10} {v:10} {compare(clip, base, None if v in off else by_itself)}')
        if not still:
            for v, clip in clips.items():
                print(f'{moment:10} {v:10} {turns(clip)}')


if __name__ == '__main__':
    main()

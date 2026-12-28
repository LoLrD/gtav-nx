#!/usr/bin/env python3
"""reflections/shot_<n>.bin of gtav_diag_reflection_shot: where it was seen from, the light in each picture, and PNGs.

    python3 tools/gtav_reflection_shot.py shot_1.bin [shot_2.bin ...] --out DIR [--brightness 4]
"""
import argparse
import os

import numpy as np
from PIL import Image

RGBA16F, RGBA8, BGRA8, RGB10A2, RG11B10F = 10, 20, 24, 77, 78


def unsigned_float(bits, mantissa):
    exponent, fraction = bits >> mantissa, (bits & ((1 << mantissa) - 1)) / float(1 << mantissa)
    return np.where(exponent == 0, fraction * 2.0 ** -14, (1 + fraction) * 2.0 ** (exponent.astype(np.float64) - 15))


def decode(raw, width, height, kind):
    if kind == RGBA16F:
        return np.frombuffer(raw, '<f2').reshape(height, width, 4)[..., :3].astype(np.float64)
    if kind in (RGBA8, BGRA8):
        rgb = np.frombuffer(raw, 'u1').reshape(height, width, 4)[..., :3] / 255.0
        return rgb if kind == RGBA8 else rgb[..., ::-1]
    word = np.frombuffer(raw, '<u4').reshape(height, width)
    if kind == RGB10A2:
        return np.stack([(word >> shift & 1023) / 1023.0 for shift in (0, 10, 20)], -1)
    if kind == RG11B10F:
        return np.stack([unsigned_float(word & 2047, 6), unsigned_float(word >> 11 & 2047, 6), unsigned_float(word >> 22, 5)], -1)
    raise SystemExit(f'format {kind}: not known')


def read(path):
    with open(path, 'rb') as f:
        about, raw = f.read().split(b'\n\n', 1)
    lines, at, pictures = about.decode().split('\n'), 0, []
    for words in (line.split() for line in lines if line.startswith('picture ')):
        fields = {words[i]: int(words[i + 1]) for i in range(2, len(words), 2)}
        part = raw[at:at + fields['bytes']]
        at += fields['bytes']
        pictures.append((words[1], fields, decode(part, fields['width'], fields['height'], fields['format'])))
    return [line for line in lines if not line.startswith('picture ')], pictures


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('shots', nargs='+')
    ap.add_argument('--out', required=True)
    ap.add_argument('--brightness', type=float, default=1.0)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    for path in a.shots:
        about, pictures = read(path)
        name = os.path.splitext(os.path.basename(path))[0]
        print(name, '; '.join(about))
        for texture, f, rgb in pictures:
            light = rgb.reshape(-1, 3).mean(0)
            print(f"  {texture} level {f['level']} side {f['layer']} {f['width']}x{f['height']}: mean {light[0]:.4f} {light[1]:.4f} {light[2]:.4f}, "
                  f'black {(rgb.sum(2) <= 0).mean():.1%}')
            shown = (np.clip(rgb * a.brightness, 0, 1) ** (1 / 2.2) * 255).astype('u1')
            Image.fromarray(shown).save(os.path.join(a.out, f"{name}_{texture}_level{f['level']}_side{f['layer']}.png"))


if __name__ == '__main__':
    main()

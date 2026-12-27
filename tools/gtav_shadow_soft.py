#!/usr/bin/env python3
import argparse
import os
import re

SHADERS = 4
OFFSETS_RE = re.compile(r'^([ \t]*)(r\d+)\.xyzw = r\d+\.xyyx \* c255\.xyzw;\n', re.M)
NEAREST_RE = re.compile(r'^[ \t]*r\d+\.[xyzw] = select\((r\d+\.[xyzw]) > 0\.0, c253\.w, r\d+\.[xyzw]\);\n', re.M)


def rewrite(name, text, radius):
    offsets = OFFSETS_RE.search(text)
    nearest = NEAREST_RE.search(text, offsets.end())
    used = re.compile(r'^.*\b' + offsets[2] + r'\.[xyzw]+.*\n', re.M).search(text, offsets.end())
    register, lane = nearest[1].split('.')
    chosen = [m.end() for m in re.finditer(r'^[ \t]*' + register + r'\.([xyzw]+) = .* > .*;\n', text, re.M) if lane in m[1]]
    if not chosen or not offsets.end() < chosen[-1] < used.start():
        raise SystemExit(f'gtav_shadow_soft: {name}: the cascade is not chosen before the offsets are used')
    between = text[chosen[-1]:used.start()]
    if re.search(r'^[ \t]*' + register + r'\.[xyzw]*' + lane + r'[xyzw]* = ', between, re.M):
        raise SystemExit(f'gtav_shadow_soft: {name}: {nearest[1]} is written again before the offsets are used')
    line = (f'{offsets[1]}{offsets[2]}.xyzw = lerp(c255.xyzw, {offsets[2]}.xyzw, '
            f'select({nearest[1]} > 0.0, 1.0, {radius}));\n')
    return text[:used.start()] + line + text[used.start():]


def main():
    ap = argparse.ArgumentParser(description='GTA V: a wider sun shadow edge from the second cascade on')
    ap.add_argument('folder')
    ap.add_argument('--radius', default='2.0')
    args = ap.parse_args()
    shaders = 0
    for name in sorted(os.listdir(args.folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(args.folder, name)
        text = open(path, encoding='utf-8').read()
        if '#define gCSMShaderVars_deferred ' not in text or not OFFSETS_RE.search(text):
            continue
        open(path, 'w', encoding='utf-8', newline='\n').write(rewrite(name, text, args.radius))
        shaders += 1
    if shaders != SHADERS:
        raise SystemExit(f'gtav_shadow_soft: {shaders} shaders, {SHADERS} expected')
    print(f'gtav_shadow_soft: {shaders} shaders rewritten, radius {args.radius}')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import os
import re

SCALE_RE = re.compile(r'^(\s*)(r\d+)\.zw = globalScreenSize\.xy \* (c\d+)\.([xyzw])\4;\n\s*\2\.zw = \2\.zw \* \2\.xy;\n', re.M)
SPLIT_RE = re.compile(r'^([ \t]*)(r\d+)\.xy = globalScreenSize\.xy \* (c\d+)\.([xyzw])\4;\n'
                      r'((?:[ \t]*r\d+\.[xyzw]+ = tfetch2D\(depthBufferSamp_[^\n]*\n)?)'
                      r'[ \t]*(r\d+)\.xy = \2\.xy \* \6\.xy;\n', re.M)


def dither_fetch(text, at, reg, lanes):
    return re.search(r'tfetch2D\(gCSMDitherTextureSamp_Texture2DDescriptorIndex, [^,]+, ' + reg + r'\.' + lanes + ',',
                     text[at:at + 600])


def rewrite(text):
    count = 0

    def replace(m):
        nonlocal count
        indent, reg, const, lane = m.group(1), m.group(2), m.group(3), m.group(4)
        if not dither_fetch(text, m.end(), reg, 'zw'):
            return m.group(0)
        count += 1
        return f'{indent}{reg}.zw = (banjoCheckerPos(iPos.xy) + 0.5) * {const}.{lane}{lane};\n'

    def replace_split(m):
        nonlocal count
        indent, scale, const, lane, between, reg = m.groups()
        if not dither_fetch(text, m.end(), reg, 'xy'):
            return m.group(0)
        count += 1
        return (f'{indent}{scale}.xy = globalScreenSize.xy * {const}.{lane}{lane};\n{between}'
                f'{indent}{reg}.xy = (banjoCheckerPos(iPos.xy) + 0.5) * {const}.{lane}{lane};\n')

    text = SCALE_RE.sub(replace, text)
    return SPLIT_RE.sub(replace_split, text), count


def main():
    ap = argparse.ArgumentParser(description="GTA V: the sun shadow's tap dither per host pixel")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    shaders = 0
    for name in sorted(os.listdir(folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text, count = rewrite(text)
        if count:
            open(path, 'w', encoding='utf-8', newline='\n').write(text)
            shaders += 1
    print(f'gtav_shadow_dither_pos: {shaders} shaders rewritten')


if __name__ == '__main__':
    main()

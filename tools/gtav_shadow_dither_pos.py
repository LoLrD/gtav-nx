#!/usr/bin/env python3
import argparse
import os
import re

SCALE_RE = re.compile(r'^(\s*)(r\d+)\.zw = globalScreenSize\.xy \* (c\d+)\.([xyzw])\4;\n\s*\2\.zw = \2\.zw \* \2\.xy;\n', re.M)


def rewrite(text):
    count = 0

    def replace(m):
        nonlocal count
        indent, reg, const, lane = m.group(1), m.group(2), m.group(3), m.group(4)
        fetch = re.search(r'tfetch2D\(gCSMDitherTextureSamp_Texture2DDescriptorIndex, [^,]+, ' + reg + r'\.zw,',
                          text[m.end():m.end() + 600])
        if not fetch:
            return m.group(0)
        count += 1
        return f'{indent}{reg}.zw = (banjoCheckerPos(iPos.xy) + 0.5) * {const}.{lane}{lane};\n'

    return SCALE_RE.sub(replace, text), count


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

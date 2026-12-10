#!/usr/bin/env python3
import argparse
import os
import re

SHADERS = {'ps_5654d726fe32564f.hlsl': 6, 'ps_573d4bdc84c05b85.hlsl': 6, 'ps_cdf6f8afe6b027df.hlsl': 6,
           'ps_8b27fc3deec64ac8.hlsl': 8, 'ps_3793297c53f5fc1c.hlsl': 8, 'ps_effde92f7fdd7ee4.hlsl': 8}
TAP_RE = re.compile(r'(tfetch2D\(GBufferTextureSampler(?:2|Depth)Global_Texture2DDescriptorIndex, [^,]+, [^,]+, )'
                    r'(float2\((?:1, 0|0, 1|1, 1|1, 2|-1, -2|2, -1|-2, 1)\))')


def main():
    ap = argparse.ArgumentParser(description="GTA V: the sun shadow's smoothing taps in host pixels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name, expected in SHADERS.items():
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text, count = TAP_RE.subn(r'\1\2 / min(g_ResolutionScale, 1.0)', text)
        if count != expected:
            raise SystemExit(f'gtav_shadow_blur_host: {name}: {count} taps, {expected} expected')
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_shadow_blur_host: {len(SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import os
import re

SHADERS = ('ps_5654d726fe32564f.hlsl', 'ps_573d4bdc84c05b85.hlsl', 'ps_cdf6f8afe6b027df.hlsl')
TAP_RE = re.compile(r'(tfetch2D\(GBufferTextureSampler(?:2|Depth)Global_Texture2DDescriptorIndex, [^,]+, [^,]+, )'
                    r'(float2\((?:1, 0|0, 1|1, 1)\))')


def main():
    ap = argparse.ArgumentParser(description="GTA V: the sun shadow's 2x2 smoothing taps one host pixel apart")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name in SHADERS:
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        text, count = TAP_RE.subn(r'\1\2 / min(g_ResolutionScale, 1.0)', text)
        if count != 6:
            raise SystemExit(f'gtav_shadow_blur_host: {name}: {count} taps, 6 expected')
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_shadow_blur_host: {len(SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

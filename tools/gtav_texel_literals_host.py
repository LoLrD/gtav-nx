#!/usr/bin/env python3
import argparse
import os

SCALE = 'min(g_ResolutionScale, 1.0)'
EDITS = {
    'ps_ff2e9f6d91690fa5.hlsl': [('r2.xyzw = r0.xyxy + c254.xyzw;', f'r2.xyzw = r0.xyxy + c254.xyzw / {SCALE};')],
    'ps_798b8bb2022adb37.hlsl': [('r1.xyzw = r0.xyxy + c255.xyzw;', f'r1.xyzw = r0.xyxy + c255.xyzw / {SCALE};')],
    'ps_452c3e299a578d6c.hlsl': [('r0.xyzw = r0.xyxy + c255.zzxy;',
                                  f'r0.xyzw = r0.xyxy + c255.zzxy / float4(1.0, 1.0, {SCALE}, {SCALE});')],
    'ps_28f22fad271f220b.hlsl': [(f'r0.xy, float2({x}, {y})).xyzw;', f'r0.xy, float2({x}, {y}) / {SCALE}).xyzw;')
                                 for x, y in ((0, 1), (1, 1), (1, 0))],
    'ps_69ac17309e0fc490.hlsl': [('r0.xy, float2(1, 1)).xyzw;', f'r0.xy, float2(1, 1) / {SCALE}).xyzw;')],
}
UI_AA = [('r2.xyzw = r0.xyxy + c255.xyzw;', f'r2.xyzw = r0.xyxy + c255.xyzw / {SCALE};'),
         ('r0.zw = -r1.xy * c254.xy + r0.xy;', f'r0.zw = -r1.xy * (c254.xy / {SCALE}) + r0.xy;'),
         ('r1.xy = r1.xy * c254.xy + r0.xy;', f'r1.xy = r1.xy * (c254.xy / {SCALE}) + r0.xy;')]
EDITS['ps_973408dbb0faecc9.hlsl'] = UI_AA
EDITS['ps_5c7ee62bc8b712a9.hlsl'] = UI_AA


def main():
    ap = argparse.ArgumentParser(description="GTA V: texel steps the shaders hold as literals (1/1280, 1/640...) in "
                                             "host texels")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name, edits in EDITS.items():
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        for find, replace in edits:
            if text.count(find) != 1:
                raise SystemExit(f'gtav_texel_literals_host: {name}: {text.count(find)} matches of {find!r}')
            text = text.replace(find, replace)
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_texel_literals_host: {len(EDITS)} shaders rewritten')


if __name__ == '__main__':
    main()

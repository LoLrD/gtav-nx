#!/usr/bin/env python3
import argparse
import os

SHADER = 'vs_2f533cc7042cd4d4.hlsl'
FIND = '\tr3.w = r1.y * r1.z + r3.z;\n'
ADD = (
    '\t{\n'
    '\t\tconst float3 banjoCentre = float3(r3.x, r3.y, r3.w);\n'
    '\t\tconst float banjoW = dot(banjoCentre, float3(gWorldViewProj(0).w, gWorldViewProj(1).w, gWorldViewProj(2).w)) + gWorldViewProj(3).w;\n'
    '\t\tconst float2 banjoAcross = float2(length(float3(gWorldViewProj(0).x, gWorldViewProj(1).x, gWorldViewProj(2).x)),\n'
    '\t\t\tlength(float3(gWorldViewProj(0).y, gWorldViewProj(1).y, gWorldViewProj(2).y)));\n'
    '\t\tconst float2 banjoPixels = r1.xy * banjoAcross * g_ViewportSize * 0.5 / max(banjoW, 0.0001);\n'
    '\t\tr1.xy *= max(1.0, min(banjoPixels, 2.0) / max(banjoPixels * min(g_ResolutionScale, 1.0), 0.000001));\n'
    '\t}\n'
)


def main():
    ap = argparse.ArgumentParser(description="GTA V: small rain and snow particles as many host pixels wide as they are game pixels")
    ap.add_argument('folder')
    path = os.path.join(ap.parse_args().folder, SHADER)
    text = open(path, encoding='utf-8').read()
    count = text.count(FIND)
    if count != 1:
        raise SystemExit(f'gtav_precip_min_px: {SHADER}: {count} matches of {FIND!r}')
    open(path, 'w', encoding='utf-8', newline='\n').write(text.replace(FIND, FIND + ADD))
    print(f'gtav_precip_min_px: {SHADER} rewritten')


if __name__ == '__main__':
    main()

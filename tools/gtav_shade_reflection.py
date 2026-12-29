#!/usr/bin/env python3
import argparse
import os

ENTRY = '#ifndef __spirv__\n[shader("pixel")]\n#endif\nvoid main('
SHARE = '''float SkyOutOfSight(float3 mirrored, float sunlit, float blur)
{
	float low = saturate(0.15 * deferredLightParams(3).x - 0.25 * deferredLightParams(3).z);
	low *= saturate(8.0 * deferredLightParams(1).z + 4.0);
	float away = mirrored.x * deferredLightParams(1).x + 0.2;
	away += mirrored.y * deferredLightParams(1).y;
	away += mirrored.z * deferredLightParams(1).z;
	return saturate(low - 64.0 * sunlit) * saturate(-away * blur);
}

'''
SHADERS = {
    'ps_cdf6f8afe6b027df.hlsl': (
        ('r4.xzw = r4.wxz * c248.xxx + r7.zxy;', 'const float3 mirrored = r4.zwx;'),
        ('r4.yzw = r8.www * r7.xyz + r4.yzw;', 'r1.y -= r1.y * SkyOutOfSight(mirrored, r3.z, lod);'),
    ),
    'ps_effde92f7fdd7ee4.hlsl': (
        ('r5.xyz = r5.zxy * c248.xxx + r11.zxy;', 'const float3 mirrored = r5.yzx;'),
        ('r2.yzw = r8.www * r4.xyz + r2.yzw;', 'r1.z -= r1.z * SkyOutOfSight(mirrored, r0.w * r7.x, lod);'),
    ),
}


def replaced(name, text, find, replace):
    count = text.count(find)
    if count != 1:
        raise SystemExit(f'gtav_shade_reflection: {name}: {count} matches of {find!r}')
    return text.replace(find, replace)


def main():
    ap = argparse.ArgumentParser(description="GTA V: rough ground in the low sun's shade does not mirror the sky around the sun")
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    for name, rules in SHADERS.items():
        path = os.path.join(folder, name)
        text = replaced(name, open(path, encoding='utf-8').read(), ENTRY, SHARE + ENTRY)
        for after, line in rules:
            text = replaced(name, text, after, f'{after}\n\t{line}')
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
    print(f'gtav_shade_reflection: {len(SHADERS)} shaders rewritten')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import os
import re

SHADERS = 4
STEEP, FLAT = 0.12, 0.25
SECOND = '3EC00000'
ENTRY = '#ifndef __spirv__\n[shader("pixel")]\n#endif\nvoid main('
BLENDED = 'void CascadeShadow('
PLACE_RE = re.compile(r'^([ \t]*)r\d+\.\w+ = (r\d+\.xyz) \* gCSMShaderVars_shared\([67]\)\.xyz \+ .*;\n', re.M)
OFFSETS_RE = re.compile(r'^([ \t]*)(r\d+)\.xyzw = r\d+\.xyyx \* c255\.xyzw;\n', re.M)
CASCADE_RE = re.compile(r'^[ \t]*r\d+\.[xyzw] = select\((r\d+\.[xyzw]) > 0\.0, (c\d+)\.([xyzw]), .*\);\n', re.M)


def constant(text, register, lane):
    value = re.search(r'^[ \t]*float4 ' + register + r' = (.*);\n', text, re.M)[1]
    return re.findall(r'0x([0-9A-F]+)u?|g_C\(\d+\)\.[xyzw]', value)['xyzw'.index(lane)]


def rewrite(name, text, radius):
    blended = BLENDED in text
    start = text.index(BLENDED if blended else ENTRY)
    head, body = text[:start], text[start:]
    place, offsets = PLACE_RE.search(body), OFFSETS_RE.search(body)
    used = re.compile(r'^.*\b' + offsets[2] + r'\.[xyzw]+.*\n', re.M).search(body, offsets.end())
    cascades = list(CASCADE_RE.finditer(body))
    nearest = [m for m in cascades if m[2] + '.' + m[3] == 'c253.w']
    second = [m for m in cascades if constant(body, m[2], m[3]) == SECOND]
    if len(nearest) != 1 or len(second) != 1 or \
            not max(place.start(), offsets.start()) < second[0].start() < used.start():
        raise SystemExit(f'gtav_shadow_soft: {name}: {len(nearest)} nearest, {len(second)} second cascades, or out of order')
    register, lane = nearest[0][1].split('.')
    chosen = [m for m in re.finditer(r'^[ \t]*' + register + r'\.([xyzw]+) = (.*);\n', body, re.M)
              if lane in m[1] and m.end() <= used.start()][-1]
    if ' > ' not in chosen[2] or chosen[2].startswith('select('):
        raise SystemExit(f'gtav_shadow_soft: {name}: {nearest[0][1]} is no cascade choice where the offsets are used')
    tab = offsets[1]
    needed = f'({nearest[0][1]} <= 0.0 || s_cascadeEnds)' if blended else f'{nearest[0][1]} <= 0.0'
    lines = [(place.start(), f'{tab}const float3 across = ddx({place[2]}), down = ddy({place[2]});\n'),
             (second[0].start(), f'{tab}const bool wide = {second[0][1]} > 0.0;\n'),
             (used.start(), f'{tab}if (!s_radiusKnown)\n{tab}{{\n{tab}\ts_radiusKnown = true;\n{tab}\t[branch]\n'
                            f'{tab}\tif (wide && {needed})\n{tab}\t\ts_shadowRadius = ShadowRadius(across, down);\n{tab}}}\n'
                            f'{tab}{offsets[2]}.xyzw = lerp(c255.xyzw, {offsets[2]}.xyzw, '
                            f'wide && {nearest[0][1]} <= 0.0 ? s_shadowRadius : 1.0);\n')]
    for at, line in reversed(lines):
        body = body[:at] + line + body[at:]
    return (head + 'static bool s_radiusKnown = false;\nstatic float s_shadowRadius = 1.0;\n\n'
            'float ShadowRadius(float3 across, float3 down)\n{\n\tconst float3 normal = cross(across, down);\n'
            '\tconst float slope = abs(normal.z) * rsqrt(max(dot(normal, normal), 1e-24));\n'
            f'\treturn lerp({radius}, 1.0, smoothstep({STEEP}, {FLAT}, slope));\n}}\n\n' + body)


def main():
    ap = argparse.ArgumentParser(description='GTA V: a wider sun shadow edge in the second cascade where the light grazes')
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
        text = rewrite(name, text, args.radius)
        open(path, 'w', encoding='utf-8', newline='\n').write(text)
        shaders += 1
    if shaders != SHADERS:
        raise SystemExit(f'gtav_shadow_soft: {shaders} shaders, {SHADERS} expected')
    print(f'gtav_shadow_soft: {shaders} shaders rewritten, radius {args.radius} where the light grazes')


if __name__ == '__main__':
    main()

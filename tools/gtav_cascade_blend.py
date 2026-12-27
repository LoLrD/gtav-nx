#!/usr/bin/env python3
import argparse
import os
import re

SHADERS = 32
BAND = 2.0
ENTRY = '#ifndef __spirv__\n[shader("pixel")]\n#endif\nvoid main('
NOISE_RE = re.compile(r'(gCSMShaderVars_deferred\.w \* )(r\d+\.[xyzw]);|(r\d+\.[xyzw])( \* gCSMShaderVars_deferred\.w);')
CHOICE_RE = re.compile(r'^([ \t]*)(r\d+\.[xyzw]{3}) = (r\d+\.([xyzw])\4\4) > (r\d+\.[xyzw]{3});\n', re.M)
PARAMETER_RE = re.compile(r'\b(?:in|out) \w+ (\w+) : \w+')


def rewrite(name, text):
    start = text.index(ENTRY)
    head, body = text[:start], text[start + len(ENTRY):]
    signature = body[:body.index('\n{')]
    noise, choice = NOISE_RE.findall(body), CHOICE_RE.findall(body)
    if len(noise) != 1 or len(choice) != 1 or body.count('return;') != 1:
        raise SystemExit(f'gtav_cascade_blend: {name}: {len(noise)} noise offsets, {len(choice)} cascade choices')
    body = NOISE_RE.sub(lambda m: f'{BAND} * gCSMShaderVars_deferred.w * s_cascadeOuter;', body)
    body = CHOICE_RE.sub(lambda m: f'{m[1]}s_cascadeEdge = CascadeEdge({m[3]}, {m[5]});\n{m[0]}', body)
    names = list(dict.fromkeys(PARAMETER_RE.findall(signature)))
    inputs = ', '.join(names[:-1])
    return (head + 'static float s_cascadeOuter = 0.0;\nstatic float s_cascadeEdge = 0.0;\n\n'
            'float CascadeEdge(float3 limit, float3 reach)\n{\n'
            '\tconst float3 inside = select(limit > reach, reach - limit, -1.0);\n'
            '\treturn max(inside.x, max(inside.y, inside.z));\n}\n\nvoid CascadeShadow(' + body.rstrip('\n') + '\n\n'
            + ENTRY + signature + '\n{\n'
            f'\t{names[-1]} = 0.0;\n\tfloat outer = 1.0;\n'
            '\t[loop]\n\tfor (uint cascade = 0; cascade < 2 && outer > 0.0; ++cascade)\n\t{\n'
            '\t\tfloat4 shadow;\n\t\ts_cascadeOuter = float(cascade);\n'
            f'\t\tCascadeShadow({inputs}, shadow);\n'
            f'\t\t{names[-1]} = lerp({names[-1]}, shadow, outer);\n'
            f'\t\touter = saturate(1.0 + s_cascadeEdge / ({BAND} * gCSMShaderVars_deferred.w));\n'
            '\t}\n}\n')


def main():
    ap = argparse.ArgumentParser(description='GTA V: the sun shadow blends two cascades where one ends')
    ap.add_argument('folder')
    folder = ap.parse_args().folder
    shaders = 0
    for name in sorted(os.listdir(folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(folder, name)
        text = open(path, encoding='utf-8').read()
        if '#define gCSMShaderVars_deferred ' not in text or 'gCSMShaderVars_deferred.w' not in text:
            continue
        open(path, 'w', encoding='utf-8', newline='\n').write(rewrite(name, text))
        shaders += 1
    if shaders != SHADERS:
        raise SystemExit(f'gtav_cascade_blend: {shaders} shaders, {SHADERS} expected')
    print(f'gtav_cascade_blend: {shaders} shaders rewritten')


if __name__ == '__main__':
    main()

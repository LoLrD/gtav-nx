#!/usr/bin/env python3
import argparse
import os
import re

LIST = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gtav_smoke_shaders.txt')
MARK = '#define g_Particles g_C(60)\n'
START = '\tCubeMapData cubeMapData = (CubeMapData)0;\n'
OUTPUT = '\toC0.xyzw = r0.xyzw;\n'
ALPHA_RE = re.compile(r'^\tps = saturate\((r\d+)\.([xyzw]) \* ps\);$')
STATEMENT_RE = re.compile(r'^\t(?:(r\d+)\.([xyzw]+)|(ps)) = (.*);$')
TOKEN_RE = re.compile(r'\b(r\d+|c\d+|ps|g[A-Z]\w*|globalScalars\d*)\b(?:\.([xyzw]+))?')
SPRITE_RE = re.compile(r'tfetch2D\(DiffuseTexSampler_Texture2DDescriptorIndex, DiffuseTexSampler_SamplerDescriptorIndex, '
                       r'r1\.(xy|zw), float2\(0, 0\)\)')
WHOLE_RE = re.compile(r'\bdot\(')
FRAMES = {'xy': 'spriteFrame', 'zw': 'spriteNextFrame'}


def shaders():
    with open(LIST, encoding='utf-8') as f:
        return [line.split()[:2] for line in f if line.strip() and line[0] != '#']


def narrowed(expression, picked, width):
    def token(m):
        swizzle = m[2]
        return m[0] if not swizzle or len(swizzle) != width or width == 1 else f'{m[1]}.' + ''.join(swizzle[k] for k in picked)
    return expression if WHOLE_RE.search(expression) else TOKEN_RE.sub(token, expression)


def ahead(body):
    lines = body.split('\n')
    at = [k for k, line in enumerate(lines) if ALPHA_RE.match(line)]
    assert len(at) == 1
    register, lane = ALPHA_RE.match(lines[at[0]]).groups()
    needed, kept, frames = {(register, lane)}, [], set()
    for k in range(at[0] - 1, -1, -1):
        m = STATEMENT_RE.match(lines[k])
        assert m, lines[k]
        target, mask, expression = m[1] or 'ps', m[2] or 'x', m[4]
        picked = [i for i, c in enumerate(mask) if (target, c) in needed]
        if not picked:
            continue
        needed -= {(target, mask[i]) for i in picked}
        fetch = SPRITE_RE.match(expression)
        if fetch:
            frames.add(fetch[1])
            source = FRAMES[fetch[1]] + '.' + ''.join(expression[fetch.end() + 1:][i] for i in picked)
        else:
            assert 'tfetch' not in expression, expression
            source = narrowed(expression, picked, len(mask))
            for t in TOKEN_RE.finditer(source):
                if t[1] == 'ps':
                    needed.add(('ps', 'x'))
                elif t[1][0] == 'r':
                    needed |= {(t[1], c) for c in t[2]}
        name = 'ahead' if target == 'ps' else f'{target}.' + ''.join(mask[i] for i in picked)
        kept.append((name, source))
    assert frames == set(FRAMES), frames
    registers = sorted({name.split('.')[0] for name, _ in kept if name != 'ahead'} | {r for r, _ in needed} | {register})
    assert all(r[0] == 'r' and int(r[1:]) < 10 for r, _ in needed), needed

    def renamed(expression):
        return re.sub(r'\b(r\d+)\b', r'ahead_\1', re.sub(r'\bps\b', 'ahead', expression))
    out = [f'\tconst float4 {FRAMES[c]} = tfetch2D(DiffuseTexSampler_Texture2DDescriptorIndex, '
           f'DiffuseTexSampler_SamplerDescriptorIndex, r1.{c}, float2(0, 0));' for c in FRAMES]
    out += ['\tfloat ahead = 0.0;'] + [f'\tfloat4 ahead_{r} = {r};' for r in registers]
    out += [f'\t{renamed(name)} = {renamed(source)};' for name, source in reversed(kept)]
    out += [f'\tif (ahead_{register}.{lane} * iTexCoord0.w < g_Particles.y)', '\t\tdiscard;', '']
    return '\n'.join(out) + SPRITE_RE.sub(lambda m: FRAMES[m[1]], body)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('folder')
    folder = parser.parse_args().folder
    added = left = 0
    for name, kind in shaders():
        path = os.path.join(folder, f'ps_{name}.hlsl')
        if not os.path.isfile(path):
            continue
        with open(path, encoding='utf-8') as f:
            text = f.read()
        if MARK in text:
            continue
        if kind == 'adds':
            assert text.count(OUTPUT) == 1, name
            text = text.replace(OUTPUT, OUTPUT + '\toC0.w *= 1.0 - g_Particles.x;\n')
            added += 1
        else:
            start = text.rindex(START) + len(START)
            text = text[:start] + '\n' + ahead(text[start:].lstrip('\n'))
            left += 1
        entry = text.rindex('\n#ifndef __spirv__\n[shader("pixel")]') + 1
        text = text[:entry] + MARK + '\n' + text[entry:]
        with open(path, 'w', encoding='utf-8') as f:
            f.write(text)
    print(f'particles: {added} shaders that only add light keep a layer as clear as it was, {left} leave what does not show before '
          f'the lighting')


if __name__ == '__main__':
    main()

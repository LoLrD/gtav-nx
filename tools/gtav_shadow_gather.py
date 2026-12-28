#!/usr/bin/env python3
import argparse
import os
import re
import struct

SHADERS = 4
WIDTH, HEIGHT = 640, 2560
ENTRY = '#ifndef __spirv__\n[shader("pixel")]\n#endif\nvoid main('
FETCH_RE = re.compile(r'^\t(r\d+\.[xyzw]) = tfetch2D\(gCSMShadowTextureSamp_Texture2DDescriptorIndex, '
                      r'gCSMShadowTextureSamp_SamplerDescriptorIndex, (r\d+)\.([xyzw])([xyzw]), float2\(0, 0\)\)\.x;\n', re.M)
OFFSETS_RE = re.compile(r'^\t(r\d+)\.xyzw = r\d+\.xyyx \* c255\.xyzw;\n', re.M)
ASSIGN_RE = re.compile(r'(?:(r\d+)\.([xyzw]+)|ps) = (.*);')
TERM_RE = re.compile(r'(r\d+|c\d+|ps)(?:\.([xyzw]+))?')
CORNERS = {(-1, 1): 'x', (1, 1): 'y', (1, -1): 'z', (-1, -1): 'w'}
BLOCKS = {'xz': 'firstBlock', 'yw': 'secondBlock'}
FUNCTION = '''float4 ShadowBlock(float2 place)
{
	return getTexture2D(gCSMShadowTextureSamp_Texture2DDescriptorIndex).GatherRed(
		g_SamplerDescriptorHeap[RENUT_SAMPLER_INDEX(gCSMShadowTextureSamp_SamplerDescriptorIndex)], place);
}

'''


def literals(path):
    with open(path, 'rb') as f:
        data = f.read()
    code, physical = struct.unpack_from('>2I', data, 4)
    at = struct.unpack_from('>I', data, 0x14)[0] + 20
    found = {}
    while at + 8 <= code:
        register, count, offset = struct.unpack_from('>HHI', data, at)
        if count == 0 or offset >= physical:
            break
        for k in range(count // 4):
            found[f'c{(register & 0xFF) + k}'] = struct.unpack_from('>4f', data, code + offset + 16 * k)
        at += 8
    return found


def follow(lines, offsets, constants):
    values = {f'{offsets}.{lane}': ((lane,), 0.0) for lane in 'xyzw'}

    def term(text, k):
        m = TERM_RE.fullmatch(text)
        if not m:
            return None
        name = 'ps' if m[1] == 'ps' else f'{m[1]}.{m[2][k if len(m[2]) > 1 else 0]}'
        if name[0] == 'c':
            return (), constants[m[1]]['xyzw'.index(name[-1])]
        return values.setdefault(name, ((name,), 0.0))

    for number, line in enumerate(lines):
        m = ASSIGN_RE.fullmatch(line.strip())
        if not m:
            continue
        targets = [f'{m[1]}.{lane}' for lane in m[2]] if m[1] else ['ps']
        parts = m[3].split(' + ')
        sums = []
        for k, target in enumerate(targets):
            terms = [term(part, k) for part in parts]
            sums.append((tuple(sorted(sum((t[0] for t in terms), ()))), sum(t[1] for t in terms)) if None not in terms
                        else ((f'{target}@{number}',), 0.0))
        values.update(zip(targets, sums))
    return values


def rewrite(name, text, constants):
    start = text.index(ENTRY)
    head, body = text[:start], text[start:]
    fetches, offsets = list(FETCH_RE.finditer(body)), OFFSETS_RE.search(body)
    if len(fetches) != 8 or offsets.end() > fetches[0].start():
        raise SystemExit(f'gtav_shadow_gather: {name}: {len(fetches)} fetches of the shadow map')
    register, centre = offsets[1], constants['c254']
    values = follow(body[offsets.end():fetches[0].start()].split('\n'), register, constants)
    places, corners = set(), {}
    for fetch in fetches:
        (across, u), (down, v) = values[f'{fetch[2]}.{fetch[3]}'], values[f'{fetch[2]}.{fetch[4]}']
        lanes = across[1] + down[1]
        texels = ((u - centre['xyzw'.index(across[1])]) * WIDTH, (v - centre['xyzw'.index(down[1])]) * HEIGHT)
        if lanes not in BLOCKS or any(abs(abs(t) - 0.5) > 0.002 for t in texels):
            raise SystemExit(f'gtav_shadow_gather: {name}: {fetch[1]} reads {lanes} {texels} texels off')
        places.add((across[0], down[0]))
        corners[fetch[1]] = lanes, CORNERS[tuple(1 if t > 0 else -1 for t in texels)]
    bases = [[k for k, value in values.items() if value == ((base,), 0.0)] for base in next(iter(places))]
    if len(places) != 1 or len(set(corners.values())) != 8 or any(len(base) != 1 for base in bases) or \
            any(values[f'{register}.{lane}'] != ((lane,), 0.0) for lane in 'xyzw'):
        raise SystemExit(f'gtav_shadow_gather: {name}: the fetches are no two blocks of 2x2 texels')
    blocks = ''.join(f'\tconst float4 {block} = ShadowBlock(float2({bases[0][0]}, {bases[1][0]}) + '
                     f'({register}.{lanes} + c254.{lanes}));\n' for lanes, block in BLOCKS.items())
    at = fetches[0].start()
    body = body[:at] + blocks + FETCH_RE.sub(lambda m: f'\t{m[1]} = {BLOCKS[corners[m[1]][0]]}.{corners[m[1]][1]};\n', body[at:])
    return head + FUNCTION + body


def main():
    ap = argparse.ArgumentParser(description="GTA V: the sun shadow reads each block of 2x2 texels of its map at once")
    ap.add_argument('folder')
    ap.add_argument('--containers', required=True)
    args = ap.parse_args()
    shaders = 0
    for name in sorted(os.listdir(args.folder)):
        if not name.startswith('ps_'):
            continue
        path = os.path.join(args.folder, name)
        with open(path, encoding='utf-8') as f:
            text = f.read()
        if '#define gCSMShaderVars_deferred ' not in text or not OFFSETS_RE.search(text):
            continue
        constants = literals(os.path.join(args.containers, name.replace('.hlsl', '.bin')))
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(rewrite(name, text, constants))
        shaders += 1
    if shaders != SHADERS:
        raise SystemExit(f'gtav_shadow_gather: {shaders} shaders, {SHADERS} expected')
    print(f'gtav_shadow_gather: {shaders} shaders rewritten')


if __name__ == '__main__':
    main()

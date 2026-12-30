"""The host layouts (render/vertex_format.cpp BuildHostVertexLayout, deko3d) of a game's vertex declarations: a declaration a
line, stream:offset:type:usage:index for each element (tools/gtav_vertex_layouts.cpp), and "code" behind one the game's own code
declares: the others are its models'."""
import os
import re

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOCATIONS = os.path.join(ROOT, 'app', 'thirdparty', 'reblue-XenosRecomp', 'XenosRecomp', 'shader_common.h')
STREAMS = 16
USAGES = ('Position', 'BlendWeight', 'BlendIndices', 'Normal', 'PointSize', 'TexCoord', 'Tangent', 'Binormal', 'TessFactor',
          'PositionT', 'Color', 'Fog', 'Depth', 'Sample')
FLOATS = {36: ('R32_FLOAT', 1), 37: ('R32G32_FLOAT', 2), 57: ('R32G32B32_FLOAT', 3), 38: ('R32G32B32A32_FLOAT', 4),
          31: ('R16G16_FLOAT', 1), 32: ('R16G16B16A16_FLOAT', 2)}
WHOLES = {6: ('R8G8B8A8', 4, 1), 25: ('R16G16', 2, 1), 26: ('R16G16B16A16', 4, 2)}
COMPONENTS = {36: 1, 37: 2, 57: 3, 38: 4, 31: 2, 32: 4}


def host_format(kind, packed=True):
    """(plume's RenderFormat by name, its words) of a D3DDECLTYPE"""
    form, signed, integer = kind & 63, kind >> 8 & 1, kind >> 9 & 1
    lanes = [kind >> (10 + 3 * i) & 7 for i in range(4)]
    if form == 7:
        if packed and not integer and lanes[:3] == [0, 1, 2] and 3 <= lanes[3] <= 5:
            return ('R10G10B10A2_SNORM_VERTEX' if signed else 'R10G10B10A2_UNORM_VERTEX'), 1
        return 'R32G32B32A32_FLOAT', 4
    count = COMPONENTS[form] if form in COMPONENTS else WHOLES[form][1] if form in WHOLES else 0
    plain = lanes == [i if i < count else 5 if i == 3 else 4 for i in range(4)]
    if form in FLOATS and plain:
        return FLOATS[form]
    if form in WHOLES:
        name, _, words = WHOLES[form]
        if not integer and plain:
            return f'{name}_{"SNORM" if signed else "UNORM"}', words
        if integer and plain and packed:
            return f'{name}_{"SSCALED" if signed else "USCALED"}', words
        if form == 6 and not integer and not signed and lanes == [2, 1, 0, 3]:
            return 'B8G8R8A8_UNORM', 1
    return 'R32G32B32A32_FLOAT', 4


def input_locations():
    """{(usage, index): location}"""
    text = open(LOCATIONS, encoding='utf-8').read()
    text = text[text.index('#define RENUT_VERTEX_INPUT_LOCATIONS(X)'):]
    rows = re.findall(r'\bX\((\w+), +(\d+), +(\d+)\)', text[:text.index('\n\n')])
    return {(USAGES.index(u), int(i)): int(n) for u, i, n in rows}


def fed(strides, elements):
    """a layout as a pipeline list has it, by what its streams give"""
    return tuple(strides), tuple(sorted(tuple(e) for e in elements if e[2] < STREAMS and strides[e[2]]))


def code_shaders(effects, passes):
    """the vertex shaders of the effects no model of the game has a material of (a name a line), by its passes
    (shaders/gtav/effect_passes.txt)"""
    names = set(open(effects, encoding='utf-8').read().split())
    return {vs for effect, _, vs, _ in (line.split() for line in open(passes, encoding='utf-8') if line.strip()) if effect in names}


def read(path, formats, packed=True, code=False):
    """[(the streams' strides, ((location, format, stream, offset), ...))]; formats: plume's RenderFormat, number -> name.
    code: only those the game's own code declares"""
    lines = [line.split() for line in open(path, encoding='utf-8')]
    return list(dict.fromkeys(host_layouts([words for words in lines if not code or words[-1:] == ['code']], formats, packed)))


def host_layouts(lines, formats, packed=True):
    """the layout of each declaration, its elements split"""
    number, places, out = {n: k for k, n in formats.items()}, input_locations(), []
    for line in lines:
        strides, elements, seen = [0] * STREAMS, [], set()
        for element in line[:-1] if line[-1:] == ['code'] else line:
            stream, _, kind, usage, index = element.split(':')
            place = places.get((int(usage), int(index)))
            if place is None or place in seen:
                continue
            seen.add(place)
            name, words = host_format(int(kind, 16), packed)
            elements.append((place, number[name], int(stream), strides[int(stream)]))
            strides[int(stream)] += 4 * words
        if elements:
            out.append((tuple(strides), tuple(elements)))
    return out

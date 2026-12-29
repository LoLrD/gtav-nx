#!/usr/bin/env python3
"""A vertex shader's raw input constants come from the model it draws: the predictor's kin do not have to share them, and a console's
variant counts as predicted only with every layout that feeds the shader. One the game's own code declares may feed a part of a
shader's inputs, and a layout a list has drawn with is asked for as this build packs it.
  python tools/tests/variant_layout_words_test.py
"""
import contextlib
import io
import os
import struct
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_cache as dvc  # noqa: E402
import deko3d_variant_predict as dvp  # noqa: E402
import vertex_layouts  # noqa: E402

failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL:', what)


def shader(*constants):
    return '#version 460\n' + ''.join(f'#ifndef SPIRV_CROSS_CONSTANT_ID_{c}\n#define SPIRV_CROSS_CONSTANT_ID_{c} 0u\n#endif\n'
                                      for c in constants)


class Stub(dvp.Predictor):
    def __init__(self, texts, seen, kin):
        self.texts, self.seen_vs, self.table = texts, seen, {}
        self.kin = {('vs', vs): [kin] for vs in kin}

    def glsl(self, prefix, h):
        return self.texts[h]


OTHER, DRAWN, NEW = 'A' * 16, 'B' * 16, 'C' * 16
FETCH = 0x7D9A23A7
p = Stub({DRAWN: shader(905, 923, 932, 1430, 1444), NEW: shader(905, 932, 981, 1430, 1435, 1438), OTHER: shader(904, 905, 932)},
         {DRAWN: [{923: FETCH, 932: 5}], OTHER: [{932: 5}]}, {DRAWN, NEW, OTHER})
check(list(p.vertex_words(NEW)) == [{932: 5, 981: FETCH}], f'the words of a kin with another vertex layout: {list(p.vertex_words(NEW))}')

text, name = shader(905, 1430), 'vs_' + NEW
layouts = [{1430: 0x80000003}, {1430: 0x8000000A}]
keys = [dvc.fnv1a64(dvc.variant_text(text, dvc.variant_defines(dvc.spec_defaults(text), {905: 15, **one})).encode()) for one in layouts]


def asked(made, line):
    with tempfile.TemporaryDirectory() as folder:
        open(os.path.join(folder, name + '.glsl'), 'w', encoding='utf-8').write(text)
        path = os.path.join(folder, 'asked.txt')
        open(path, 'w', encoding='utf-8').write(line + '\n')
        said = io.StringIO()
        with contextlib.redirect_stdout(said):
            dvc.console_check(path, dict.fromkeys(made), folder, lambda *_: (text, None), {}, lambda _: layouts)
        return ' 0 not predicted' in said.getvalue()


check(asked(keys, f'{name}: 905 15u;'), 'a variant without a layout, made with each of them')
check(not asked(keys[:1], f'{name}: 905 15u;'), 'a variant made with one layout of two')
check(not asked(keys, f'{name}: 905 7u;'), 'a variant nobody made')
check(asked(keys[:1], f'{name}: 905 15u;1430 {layouts[0][1430]}u;'), 'a variant with its layout named')
formats = dvc.render_formats()
number = {name: k for k, name in formats.items()}
words = [1430 + k for k in (0, 5, 8, 12)]
text = shader(905, *words) + ''.join(f'const uint g_rv{k - 1430} = SPIRV_CROSS_CONSTANT_ID_{k};\n' for k in words)
defaults = dvc.spec_defaults(text)
DRAWN_IN_CODE = '0:0:002C23A5:0:0 0:8:00182886:10:0 0:12:002C23A5:5:0'
MODEL = '0:0:002A23B9:0:0 0:12:001A2187:3:0 0:16:00182886:10:0 0:20:002C23A5:5:0'
NO_POSITION = '0:0:002C23A5:5:0'


def record(strides, elements):
    body = bytearray(480)
    struct.pack_into('<Q', body, 0, int(NEW, 16))
    for stride in strides:
        body += struct.pack('<BI', stride != 0, stride)
    body += struct.pack('<I', len(elements))
    for element in elements:
        body += struct.pack('<BI4I', 0, 0, *element)
    return struct.pack('<I', len(body)) + body


with tempfile.TemporaryDirectory() as folder:
    path, drawn = os.path.join(folder, 'layouts.txt'), os.path.join(folder, 'drawn.bin')
    open(path, 'w', encoding='utf-8').write(f'{DRAWN_IN_CODE} code\n{MODEL}\n{NO_POSITION} code\n')
    known, in_code = vertex_layouts.read(path, formats), vertex_layouts.read(path, formats, code=True)
    whole = dvc.layout_sets(text, defaults, known, formats)
    in_part = dvc.layout_sets(text, defaults, known, formats, in_code)
    check(len(known) == 3 and len(in_code) == 2, f'the layouts the code declares: {len(in_code)} of {len(known)}')
    check(len(whole) == 1 and set(whole[0]) == set(words), f'a model feeds every input: {whole}')
    check(whole[0] in in_part and {} in in_part and len(in_part) == 3, f'the code\'s layout and none beside it: {in_part}')
    check(any(set(s) == {1430, 1438, 1442} for s in in_part), f'a layout without the normal: {in_part}')
    old = vertex_layouts.host_layouts([MODEL.split()], formats, packed=False)[0]
    check(old not in known and number['R32G32B32A32_FLOAT'] in {e[1] for e in old[1]}, f'the normal of an older build: {old}')

    def missed(layouts, sets):
        header = struct.pack('<4sIII', b'RNPL', 11, 480, vertex_layouts.STREAMS)
        open(drawn, 'wb').write(header + b''.join(record(*one) for one in layouts))
        with contextlib.redirect_stdout(io.StringIO()):
            return dvc.layout_check([drawn], path, formats, lambda *_: (text, defaults), lambda *_: sets)

    check(missed([in_code[0], known[1]], in_part) == 0, 'layouts drawn, made')
    check(missed([in_code[0], known[1]], whole) == 1, 'a layout of the code drawn, not made')
    check(missed([old], whole) == 0, 'a layout an older build expanded, made as this one packs it')
    check(missed([((8, *[0] * 15), ((0, number['R32G32_FLOAT'], 0, 0),))], in_part) == 1, 'a layout no file of the game has')
print('ALL OK' if not failures else f'{failures} WRONG')
sys.exit(bool(failures))

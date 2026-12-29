#!/usr/bin/env python3
"""A vertex shader's raw input constants come from the model it draws: the predictor's kin do not have to share them, and a console's
variant counts as predicted only with every layout that feeds the shader.
  python tools/tests/variant_layout_words_test.py
"""
import contextlib
import io
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_cache as dvc  # noqa: E402
import deko3d_variant_predict as dvp  # noqa: E402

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
print('ALL OK' if not failures else f'{failures} WRONG')
sys.exit(bool(failures))

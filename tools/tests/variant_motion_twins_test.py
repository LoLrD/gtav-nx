#!/usr/bin/env python3
"""A thing that moves by itself is drawn once more for TAA and FSR 3.1, with a pixel shader of ours that reads nothing of the vertex shader:
its vertex shader is also predicted as a pass of depth alone draws it, for the passes of the scene that write depth and for no other.
  python tools/tests/variant_motion_twins_test.py
"""
import os
import sys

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


VS, STREET, GLASS, SHADOW, MAP = ('%016X' % n for n in range(1, 6))
PASSES = [('default', 'deferred_draw', VS, STREET), ('glass', 'draw', VS, GLASS), ('default', 'wdcascade_draw', VS, SHADOW),
          ('default', 'cube_draw', VS, MAP), ('default', 'deferred_draw', VS, dvp.ZERO)]
FACTS = {dvc.FLAG_TESS: 0, dvc.FLAG_GS: 0, dvc.FLAG_DEPTH_WRITES: 1}
WORDS, PIXEL = {932: 5, 981: 7}, {903: 8, 950: 32768}
TWIN = ((VS, dvp.ZERO), {**FACTS, **WORDS})


def twins(drawn, predicted=()):
    return dvp.motion_twins([((VS, ps), spec) for ps, spec in drawn], [((VS, ps), spec, score) for ps, spec, score in predicted], PASSES,
                            lambda vs: {932, 981})


whole = {**FACTS, **WORDS, **PIXEL}
check(twins([(STREET, whole)]) == [(*TWIN, 1.0)], f'a thing of the street: {twins([(STREET, whole)])}')
check(twins([(GLASS, whole)]) == [(*TWIN, 1.0)], 'a pass drawn forward that writes depth')
check(twins([(GLASS, {**whole, dvc.FLAG_DEPTH_WRITES: 0})]) == [], 'one that writes no depth has no motion of its own')
check(twins([(STREET, {**whole, dvc.FLAG_GS: 1})]) == [], 'nor has a rectangle or a point')
check(twins([(SHADOW, whole), (MAP, whole)]) == [], 'shadows and the reflection map are not drawn for it')
check(twins([(STREET, whole), (dvp.ZERO, {**FACTS, **WORDS})]) == [], 'one that depth alone draws already is not added again')
check(twins([(STREET, whole)], [(GLASS, {**whole, 903: 4}, 0.3)]) == [(*TWIN, 1.0)], 'pixel words make no second one')
check(twins([], [(STREET, whole, 0.2), (GLASS, whole, 0.6)]) == [(*TWIN, 0.6)], 'two sources: one, with the higher score')

text = '#version 460\n#ifndef SPIRV_CROSS_CONSTANT_ID_905\n#define SPIRV_CROSS_CONSTANT_ID_905 4294967295u\n#endif\n' \
       'layout(location = 0) out vec4 a;\nlayout(location = 3) out vec4 b;\n'
check(dvc.stage_spec('vs', TWIN[1], text, None, False).get(905) == 0, 'the builder leaves every output of it out, as the console asks')

print('ALL OK' if not failures else f'{failures} WRONG')
sys.exit(bool(failures))

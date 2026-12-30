#!/usr/bin/env python3
"""A target with more than one sample leaves the sample mask and alpha to coverage to the chip: every pipeline of the reflections'
passes is also predicted without the shader's own two, and no other pass gets such a twin.
  python tools/tests/variant_multisampled_twins_test.py
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_predict as dvp  # noqa: E402

failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL:', what)


VS, CUBE, DISH, WATER, STREET = ('%016X' % n for n in range(1, 6))
PASSES = [('default', 'cube_draw', VS, CUBE), ('default', 'paraboloid_draw', VS, DISH), ('default', 'waterreflection_draw', VS, WATER),
          ('default', 'deferred_draw', VS, STREET), ('default', 'cube_draw', VS, dvp.ZERO)]
MASKED, COVERED, PLAIN = {915: 17, 916: 512, 901: 8}, {915: 32, 916: 391, 901: 8}, {915: 32, 916: 512, 901: 8}


def twins(drawn, predicted=()):
    return dvp.multisampled_twins([((VS, ps), spec) for ps, spec in drawn], [((VS, ps), spec, score) for ps, spec, score in predicted], PASSES)


for shader in (CUBE, DISH, WATER):
    check(twins([(shader, MASKED)]) == [((VS, shader), PLAIN, 1.0)], f'the sample mask of {shader}: {twins([(shader, MASKED)])}')
    check(twins([(shader, COVERED)]) == [((VS, shader), PLAIN, 1.0)], f'alpha to coverage of {shader}: {twins([(shader, COVERED)])}')
check(twins([(STREET, MASKED), (dvp.ZERO, MASKED)]) == [], 'a pass of the scene has no such twin')
check(twins([(CUBE, PLAIN)]) == [], 'a plain pipeline is its own twin')
check(twins([(CUBE, MASKED)], [(CUBE, PLAIN, 0.4)]) == [], 'a twin that is already predicted is not added again')
check(twins([(CUBE, {901: 8})]) == [], 'words a record lacks are not made up')
check(twins([], [(CUBE, MASKED, 0.2), (CUBE, COVERED, 0.6)]) == [((VS, CUBE), PLAIN, 0.6)], 'two sources of a twin: one, with the higher score')

print('ALL OK' if not failures else f'{failures} WRONG')
sys.exit(bool(failures))

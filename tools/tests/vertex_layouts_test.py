#!/usr/bin/env python3
"""Every vertex layout the recorded pipeline lists have is among those of the game's files (shaders/gtav/vertex_layouts.txt).
  python tools/tests/vertex_layouts_test.py
"""
import glob
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import deko3d_variant_cache  # noqa: E402
import vertex_layouts  # noqa: E402

FOLDER = os.path.join(ROOT, 'shaders', 'gtav')


def fed(strides, elements):
    return strides, tuple(sorted(tuple(e) for e in elements if e[2] < vertex_layouts.STREAMS and strides[e[2]]))


formats = deko3d_variant_cache.render_formats()
known = {fed(*layout) for layout in vertex_layouts.read(os.path.join(FOLDER, 'vertex_layouts.txt'), formats, packed=False)}
drawn = {fed(*layout) for path in glob.glob(os.path.join(FOLDER, 'pipeline_list_*.bin'))
         for layout in deko3d_variant_cache.read_layouts(path)}
missing = drawn - known
for strides, elements in sorted(missing):
    print('FAIL: not in the game\'s files:', [s for s in strides if s], [(e[0], formats[e[1]], e[2], e[3]) for e in elements])
print(f'{len(drawn)} layouts drawn, {len(known)} known, {len(missing)} missing')
sys.exit(bool(missing))

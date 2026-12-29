#!/usr/bin/env python3
"""The skins and clothes the game composes for GTA Online's characters go back to guest memory where it asked for them, and what was
made from that memory is read again: each level at its own place, the store cards marked, nothing written over the CPU's later data.
  python tools/tests/gtav_skin_readback_test.py
"""
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TEXT = open(os.path.join(ROOT, 'app', 'src', 'renut_engine', 'gpu', 'render', 'draw.cpp'), encoding='utf-8').read()

failures = 0


def check(cond, what):
    global failures
    if not cond:
        failures += 1
        print('FAIL:', what)


def body(name):
    at = TEXT.index(name)
    return TEXT[at:TEXT.index('\n}\n', at)]


asked = re.findall(r'detail::QueueFixed16ReadbackLocked\(([^;]*)\);', TEXT)
check(len(asked) == 1 and asked[0].split(',')[-1].strip() == 'guest_level', f'the level the game resolved into: {asked}')
queue, write = body('void QueueFixed16ReadbackLocked('), body('void CompleteFixed16ReadbacksLocked(')
check('g_fixed16_owners.Claim(' in queue, 'its pages claimed as the copy is queued')
order = [write.find(word) for word in ('g_fixed16_owners.Stands(', 'std::memcpy(guest + at', 'MarkStoreCardsAt(', 'RestampResolveDestsLocked(')]
check(-1 not in order and order == sorted(order), f'the owner asked, the texels written, the cards marked, the resolve stamped again: {order}')
print('ALL OK' if not failures else f'{failures} WRONG')
sys.exit(bool(failures))

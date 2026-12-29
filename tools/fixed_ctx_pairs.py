#!/usr/bin/env python3
"""The host functions that enter the game's code without its registers in x27, by name: the "[fixed ctx]" lines a build with
RENUT_FIXED_CTX_CHECK writes to its log and to rex_crash.log, resolved with the same build's link map.

  python tools/fixed_ctx_pairs.py renut.log [rex_crash.log ...] --map renut.map        exit code 1 when there are any"""
import argparse
import bisect
import os
import re
import shutil
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import hot_data_carry  # noqa: E402

PART = re.compile(r'^(?:hot|unlikely|startup|exit|cold)\.')
LINE = re.compile(r'\[fixed ctx\] (\S+) entered .*image\+0x([0-9a-f]+)')


def pairs(paths):
    return sorted({(m[1], int(m[2], 16)) for path in paths for m in LINE.finditer(open(path, encoding='utf-8', errors='replace').read())})


def places(path):
    functions = sorted(hot_data_carry.functions(path))
    starts = [address for address, _, _ in functions]

    def place(at):
        k = bisect.bisect_right(starts, at - 1) - 1
        if k < 0 or at > functions[k][0] + functions[k][1]:
            return None, at
        return functions[k][2], at - functions[k][0]
    return place


def plain(names):
    tool = shutil.which('c++filt') or shutil.which('llvm-cxxfilt')
    if not tool or not names:
        return dict(zip(names, names))
    bare = [PART.sub('', name).split('.', 1)[0] for name in names]
    out = subprocess.run([tool], input='\n'.join(bare), capture_output=True, text=True, check=True).stdout.split('\n')
    return dict(zip(names, out))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log', nargs='+')
    ap.add_argument('--map', required=True)
    a = ap.parse_args()
    found = pairs(a.log)
    place = places(a.map)
    callers = [(name, *place(at)) for name, at in found]
    names = plain(sorted({caller for _, caller, _ in callers if caller}))
    for name, caller, offset in callers:
        print('%-28s called by %s' % (name, '%s +%#x' % (names[caller], offset) if caller else 'image+%#x, in no function of the map' % offset))
    print('%d pairs' % len(found))
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main())

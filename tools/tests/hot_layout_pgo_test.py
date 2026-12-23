"""Game-code idea 67 (tools/hot_layout.py --make-list-pgo): app/config/hot_functions.txt names generated functions only,
none of the copies' lists that is on (in place their originals never run; those of a copy that is off do), each once.

    python tools/tests/hot_layout_pgo_test.py
"""
import glob
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, 'tools'))
import localize_native as ln  # noqa: E402


def main():
    names = [l.strip() for l in open(os.path.join(ROOT, 'app', 'config', 'hot_functions.txt'), encoding='utf-8')
             if l.strip() and not l.startswith('#')]
    if not names:
        print('hot_layout_pgo_test: OK (no list)')
        return
    # Port 979 (banjo-nx's sync): a game whose generated functions keep names (N&B: debugHookCall, meInternalAlloc)
    # lists them by name; any C name is a function's (sub_<ADDRESS> or not).
    bad = [n for n in names if not re.fullmatch(r'[A-Za-z_]\w*', n)]
    if bad:
        sys.exit('FAIL: not a generated function: %s' % bad[:3])
    if len(set(names)) != len(names):
        sys.exit('FAIL: a name twice')
    copies = set()
    for lst in glob.glob(os.path.join(ROOT, 'app', 'src', 'cpu', 'hot', 'localized*.txt')):
        copies |= {name for name, opts, _ in ln.list_entries(lst) if not opts.get('off')}
    both = sorted(set(names) & copies)
    if both:
        sys.exit('FAIL: %d copies listed hot as generated functions: %s' % (len(both), both[:3]))
    print('hot_layout_pgo_test: OK (%d functions)' % len(names))


if __name__ == '__main__':
    main()

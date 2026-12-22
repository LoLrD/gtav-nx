#!/usr/bin/env python3
import argparse
import os
import re
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIST = os.path.join(ROOT, 'app', 'config', 'hot_shards.txt')
HOT = os.path.join(ROOT, 'app', 'generated', 'hot')
SOURCES = os.path.join(ROOT, 'app', 'src', 'cpu')
ENTRY = re.compile(r'^#include "n_(\w+)\.h"$', re.M)
NAMED = re.compile(r'\bn_(\w+)::')
HAND = re.compile(r'\bhand::n_(\w+)::')
OVERRIDES = re.compile(r'^#include "(cpu/hot/\w*overrides\.h)"', re.M)
OVERRIDDEN = re.compile(r'\bn_([0-9A-F]{8})\b|^\w*OVERRIDE\((\w+),', re.M)


def read(path=LIST):
    if not os.path.isfile(path):
        return {}
    with open(path, encoding='utf-8') as f:
        rows = [line.split() for line in f if line.strip() and not line.startswith('#')]
    return {name: int(shard) for name, shard in rows}


def place(name, fixed, count):
    shard = fixed.get(name, count)
    return shard if shard < count else zlib.crc32(name.encode()) % count


def misplaced(shards, sources=SOURCES):
    at = {name: k for k, names in enumerate(shards) for name in names}
    found = []
    for k in range(len(shards)):
        path = os.path.join(sources, f'banjo_hot_shard_{k}.cpp')
        if os.path.isfile(path):
            with open(path, encoding='utf-8') as f:
                found += [(name, k, at[name]) for name in sorted(set(NAMED.findall(f.read()))) if at.get(name, k) != k]
    return found


def natives_in(path):
    with open(path, encoding='utf-8') as f:
        return frozenset(HAND.findall(f.read()))


def override_headers(sources=SOURCES):
    with open(os.path.join(sources, 'banjo_hot_prelude.h'), encoding='utf-8') as f:
        found = OVERRIDES.findall(f.read())
    named = {}
    for name in found:
        with open(os.path.join(os.path.dirname(sources), name), encoding='utf-8') as f:
            named[name] = {a or b for a, b in OVERRIDDEN.findall(f.read())}
    return named


def overrides(groups, hot, sources=SOURCES):
    import codegen_memo
    named = override_headers(sources)
    paths = [os.path.join(hot, f'n_{name}.h') for names in groups for name in names]
    natives = dict(zip(paths, codegen_memo.by_file('natives', natives_in, paths)))
    found = []
    for names in groups:
        used = {one for name in names for one in (name, *natives[os.path.join(hot, f'n_{name}.h')])}
        found.append([header for header, ids in named.items() if ids & used])
    return found


def current(hot):
    found = {}
    k = 0
    while os.path.isfile(path := os.path.join(hot, f'banjo_hot_bulk_{k}.inc')):
        with open(path, encoding='utf-8') as f:
            found.update(dict.fromkeys(ENTRY.findall(f.read()), k))
        k += 1
    return found


def trained(profile, names):
    import pgo_activity
    ids = {}
    k = 0
    while os.path.isfile(path := os.path.join(profile, f'CMakeFiles#renut.dir#src#cpu#banjo_hot_shard_{k}.cpp.gcda')):
        for ident, _ in pgo_activity.read_gcda(path):
            ids.setdefault(ident, set()).add(k)
        k += 1
    found = {name: ids.get(pgo_activity.profile_id('sub_' + name if re.fullmatch(r'[0-9A-F]{8}', name) else name), ())
             for name in names}
    return {name: min(shards) for name, shards in found.items() if len(shards) == 1}


def main():
    ap = argparse.ArgumentParser(description='Keep every bulk copy in the shard the PGO profile was trained with: GCC looks '
                                             'for the counts of a function in the profile of the source that held it')
    ap.add_argument('--profile', help='write app/config/hot_shards.txt from this profile (pgo-inplace); a copy it does not '
                                      'know keeps the shard it has')
    ap.add_argument('--hot', default=HOT)
    ap.add_argument('--check', help='count the copies that are not in the shard this profile was trained with')
    a = ap.parse_args()
    now = current(a.hot)
    if not now:
        sys.exit(f'hot_shards: no bulk copies in {a.hot}')
    known = trained(a.profile or a.check, now) if a.profile or a.check else {}
    if a.check:
        away = [name for name, shard in known.items() if now[name] != shard]
        print(f'hot_shards: {len(known)} of {len(now)} copies are in the profile, {len(away)} of them in another shard')
        sys.exit(1 if away else 0)
    if not a.profile:
        ap.error('--profile or --check')
    fixed = {**now, **read(), **known}
    with open(LIST, 'w', encoding='utf-8', newline='\n') as f:
        f.write('# The shard of every bulk copy (tools/hot_shards.py --profile pgo-inplace): where the PGO profile has its counts.\n')
        f.writelines(f'{name} {fixed[name]}\n' for name in sorted(now))
    print(f'hot_shards: {len(known)} copies where the profile has them, {len(now) - len(known)} where they were')


if __name__ == '__main__':
    main()

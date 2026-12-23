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
HEAD = """# The shard of every bulk copy, in the order the shard has them (tools/hot_shards.py). A copy never leaves its shard: GCC
# looks for the counts of a function in the profile of the source that held it in training. A new copy goes to the end.
"""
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


def queue(names, fixed):
    at = {name: k for k, name in enumerate(fixed)}
    return sorted(names, key=lambda name: (at.get(name, len(at)), name))


def write(shards, fixed, path=LIST):
    rows = dict(fixed)
    for name, shard in shards.items():
        if rows.get(name) != shard:
            rows.pop(name, None)
            rows[name] = shard
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(HEAD)
        for shard in range(max(rows.values()) + 1):
            f.writelines(f'{name} {shard}\n' for name, at in rows.items() if at == shard)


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
    ap = argparse.ArgumentParser(description='The shard of every bulk copy, app/config/hot_shards.txt: GCC looks for the counts '
                                             'of a function in the profile of the source that held it in training')
    ap.add_argument('--hot', default=HOT)
    todo = ap.add_mutually_exclusive_group(required=True)
    todo.add_argument('--keep', action='store_true', help='add the copies that have no place in the list yet, where they are now')
    todo.add_argument('--profile', help='move the copies to the shards this profile was trained with (pgo-inplace)')
    todo.add_argument('--check', help='count the copies that are not in the shard this profile was trained with')
    a = ap.parse_args()
    now = current(a.hot)
    if not now:
        sys.exit(f'hot_shards: no bulk copies in {a.hot}')
    fixed = read()
    if a.keep:
        write(now, fixed)
        print(f'hot_shards: {len(now.keys() - fixed.keys())} new copies in the list')
        return
    known = trained(a.profile or a.check, now)
    away = [name for name, shard in known.items() if now[name] != shard]
    print(f'hot_shards: the profile knows {len(known)} of {len(now)} copies, {len(known) - len(away)} are where it looks for them')
    if a.profile:
        write({**now, **known}, fixed)


if __name__ == '__main__':
    main()

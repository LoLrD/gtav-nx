#!/usr/bin/env python3
import argparse
import os
import re
import zlib

import hot_shards

ENTRY = re.compile(r'^#include "n_(\w+)\.h"\n(BANJO_HOT_HOOK_BULK\(.*)$', re.M)
NAMED = re.compile(r'\bn_(\w+)\b')
PRELUDE = '#include "cpu/banjo_hot_prelude.h"'
NO_OVERRIDES = '#define BANJO_HOT_OVERRIDES "cpu/banjo_hot_no_overrides.h"'


def own_text(shard, number):
    text = shard.split(f'#include "hot/banjo_hot_bulk_{number}.inc"')[0]
    text = '\n'.join(line for line in text.split('\n') if not line.startswith(('//', '#define BANJO_HOT_')) and line != PRELUDE)
    return text.strip()


def parts(src, hot, count):
    entries, own = {}, []
    number = 0
    while os.path.isfile(shard := os.path.join(src, f'banjo_hot_shard_{number}.cpp')):
        with open(shard, encoding='utf-8') as f:
            text = own_text(f.read(), number)
        if text:
            own.append(text)
        with open(os.path.join(hot, f'banjo_hot_bulk_{number}.inc'), encoding='utf-8') as f:
            entries.update(ENTRY.findall(f.read()))
        number += 1
    found = [[] for _ in range(count)]
    names = [[] for _ in range(count)]
    first = {name: min(NAMED.findall(text)) for text in own for name in NAMED.findall(text)}
    for text in own:
        found[zlib.crc32(min(NAMED.findall(text)).encode()) % count].append(text)
    for name, hook in sorted(entries.items()):
        part = zlib.crc32(first.get(name, name).encode()) % count
        found[part].append(f'#include "hot/n_{name}.h"\n{hook}')
        names[part].append(name)
    headers = hot_shards.overrides(names, hot, src)
    return ['\n'.join([*([] if used else [NO_OVERRIDES]), PRELUDE, *part]) + '\n' for used, part in zip(headers, found)]


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    ap = argparse.ArgumentParser(description='The bulk copies of the hot shards spread over many small sources, each copy '
                                             'in the one its name picks')
    ap.add_argument('--src', default=os.path.join(root, 'app', 'src', 'cpu'))
    ap.add_argument('--hot', default=os.path.join(root, 'app', 'generated', 'hot'))
    ap.add_argument('--out', required=True)
    ap.add_argument('--parts', type=int, required=True)
    a = ap.parse_args()
    os.makedirs(a.out, exist_ok=True)
    written = 0
    for number, text in enumerate(parts(a.src, a.hot, a.parts)):
        path = os.path.join(a.out, f'banjo_hot_part_{number}.cpp')
        try:
            with open(path, encoding='utf-8') as f:
                same = f.read() == text
        except OSError:
            same = False
        if not same:
            with open(path, 'w', encoding='utf-8', newline='\n') as f:
                f.write(text)
            written += 1
    print(f'hot_parts: {written} of {a.parts} sources changed')


if __name__ == '__main__':
    main()

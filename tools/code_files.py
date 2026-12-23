#!/usr/bin/env python3
import argparse
import json
import os
import re

import pgo_activity

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LIST = os.path.join(ROOT, 'app', 'config', 'code_files.txt')
GEN = os.path.join(ROOT, 'app', 'generated')
SIDECAR = 'codegen.partition.json'
HEAD = '''# The file of every generated function: line N has the addresses of renut_recomp.N.cpp (tools/code_files.py). GCC looks for the
# counts of a function in the profile of the source that held it in training, so a function never leaves its file.
'''


def read(path=LIST):
    with open(path, encoding='utf-8') as f:
        rows = [line for line in f if not line.startswith('#')]
    return {address: number for number, row in enumerate(rows[1:]) for address in row.split()}, len(rows) - 1, int(rows[0])


def write(sidecar, path=LIST):
    rows = [[] for _ in range(sidecar['file_count'])]
    for address, number in sorted(sidecar['assignments'].items()):
        rows[number].append(address)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write(f'{HEAD}{sidecar["max_file_bytes"]}\n')
        f.writelines(' '.join(row) + '\n' for row in rows)


def load(gen):
    path = os.path.join(gen, SIDECAR)
    if not os.path.isfile(path):
        return {}
    with open(path, encoding='utf-8') as f:
        return json.load(f)


def restore(gen, path=LIST):
    places, count, budget = read(path)
    now = load(gen)
    if (now.get('file_count'), now.get('max_file_bytes')) == (count, budget) and places.items() <= now['assignments'].items():
        return False
    os.makedirs(gen, exist_ok=True)
    with open(os.path.join(gen, SIDECAR), 'w', encoding='utf-8', newline='\n') as f:
        json.dump({'assignments': dict(sorted(places.items())), 'file_count': count, 'max_file_bytes': budget, 'version': 2}, f, indent=2)
        f.write('\n')
    return True


def counts(profile):
    found = {}
    for name in os.listdir(profile):
        if match := re.search(r'renut_recomp\.(\d+)\.cpp\.gcda$', name):
            found[int(match[1])] = {ident for ident, arcs in pgo_activity.read_gcda(os.path.join(profile, name)) if any(arcs)}
    return found


def main():
    ap = argparse.ArgumentParser(description='The file of every generated function, app/config/code_files.txt')
    ap.add_argument('--gen', default=GEN)
    todo = ap.add_mutually_exclusive_group(required=True)
    todo.add_argument('--keep', action='store_true', help='write the list from the files the functions are in now')
    todo.add_argument('--restore', action='store_true', help='tell the generator the files of the list')
    todo.add_argument('--check', metavar='PROFILE', help='count the functions that are in the file this profile was trained with')
    a = ap.parse_args()
    if a.restore:
        restore(a.gen)
        return
    now = load(a.gen)
    if a.keep:
        write(now)
        print(f'code_files: {len(now["assignments"])} functions in {now["file_count"]} files')
        return
    ran = counts(a.check)
    every = set().union(*ran.values())
    ids = {address: pgo_activity.profile_id('__imp__sub_' + address) for address in now['assignments']}
    known = [address for address, ident in ids.items() if ident in every]
    home = sum(ids[address] in ran.get(now['assignments'][address], ()) for address in known)
    print(f'code_files: {len(known)} generated functions ran in training, {home} are where GCC looks for their counts')


if __name__ == '__main__':
    main()

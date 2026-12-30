#!/usr/bin/env python3
import argparse
import concurrent.futures
import glob
import os
import re
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = '/opt/devkitpro/devkitA64/bin/aarch64-none-elf-'
SOURCES = ('app/src', 'sdk/src', 'sdk/include')
BOUND = re.compile(r'\b__start_(rex_\w+)\s*\[')
DEFINED = re.compile(r'^\s*REXCVAR_DEFINE_\w+\(\s*(\w+)\s*,', re.M)
SETTINGS = 'rex_cvars'
NAME_AT = 16


def output(tool, *args):
    return subprocess.run([TOOLS + tool, *args], capture_output=True, text=True, errors='replace', check=True).stdout


def source_facts():
    bounds, settings = set(), set()
    for top in SOURCES:
        for folder, _, names in os.walk(os.path.join(ROOT, top)):
            for name in names:
                if name.endswith(('.cpp', '.h', '.inl')):
                    text = open(os.path.join(folder, name), encoding='utf-8', errors='replace').read()
                    bounds |= set(BOUND.findall(text))
                    settings |= set(DEFINED.findall(text))
    return bounds, settings


def sections_of(elf):
    found = {}
    for line in output('readelf', '-SW', elf).split('\n'):
        m = re.match(r'\s*\[\s*\d+\]\s+(\S+)\s+([A-Z_]\S*)\s+([0-9a-f]+)\s+([0-9a-f]+)\s+([0-9a-f]+)', line)
        if m:
            found[m[1]] = (m[2], *(int(m[k], 16) for k in (3, 4, 5)))
    return found


def symbols_of(elf):
    found = {}
    for line in output('nm', elf).split('\n'):
        words = line.split()
        if len(words) == 3 and re.match(r'__(start|stop)_rex_', words[2]):
            found[words[2]] = int(words[0], 16)
    return found


def text_at(data, sections, address):
    for kind, start, place, size in sections.values():
        if start and start <= address < start + size and kind != 'NOBITS':
            at = place + address - start
            return data[at:data.index(b'\0', at)].decode('utf-8', 'replace')
    return ''


def settings_of(elf, sections):
    data = open(elf, 'rb').read()
    _, _, place, size = sections[SETTINGS]
    names, at = [], place
    while at < place + size:
        length = struct.unpack_from('<I', data, at)[0]
        if length:
            names.append(text_at(data, sections, struct.unpack_from('<Q', data, at + NAME_AT)[0]))
        at += length or 8
    return names


def private_weak(folder):
    objects = glob.glob(os.path.join(folder, '*.ltrans.o'))
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        texts = pool.map(lambda path: output('nm', path), objects)
        return len(objects), {words[-1] for text in texts for words in map(str.split, text.split('\n'))
                              if len(words) == 2 and words[0] in 'wv' and '_GLOBAL__N_' in words[1]}


def main():
    ap = argparse.ArgumentParser(description='The tables the linker gathers for the Switch program are in it whole')
    ap.add_argument('elf')
    ap.add_argument('objects', help="the folder of the link's own objects (lto-cache)")
    ap.add_argument('--names', help='write the names of the settings in the program to this file')
    a = ap.parse_args()
    bounds, defined = source_facts()
    sections, symbols = sections_of(a.elf), symbols_of(a.elf)
    bad = []
    for name in sorted(bounds | {SETTINGS}):
        _, start, _, size = sections.get(name, ('', 0, 0, 0))
        named = symbols.get('__start_' + name), symbols.get('__stop_' + name)
        good = size > 0 and named == (start, start + size)
        print(f'{"ok " if good else "BAD"} {name}: {size} bytes')
        if not good:
            bad.append(name)
    objects, weak = private_weak(a.objects)
    print(f'{"BAD" if weak or not objects else "ok "} weak names no other file can define: {sorted(weak)} in {objects} objects')
    names = settings_of(a.elf, sections) if SETTINGS in sections else []
    good = bool(names) and all(names)
    print(f'{"ok " if good else "BAD"} settings: {len(set(names))} in the program, {len(defined)} defined in the sources, '
          f'{len(defined - set(names))} of them for other systems')
    if a.names:
        open(a.names, 'w', encoding='utf-8').write('\n'.join(sorted(set(names))) + '\n')
    sys.exit(bool(bad or weak or not objects or not good))


if __name__ == '__main__':
    main()

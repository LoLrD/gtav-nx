#!/usr/bin/env python3
import argparse
import collections
import json
import os
import re
import statistics
import struct
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(TOOLS)
sys.path.insert(0, TOOLS)
import codegen_cache  # noqa: E402
import codegen_signature  # noqa: E402
import codegen_times  # noqa: E402
import hot_shards  # noqa: E402

NAMED = re.compile(r'\b(8[23][0-9A-F]{6})\b')
OWN_LISTS = ('app/src/cpu/hot/localized_bulk.txt', 'app/src/cpu/hot/localized.txt', 'app/config/hot_shards.txt')
MAC_JOBS, SWITCH_JOBS, SHARD_JOBS = 5, 5, 2
CALLERS = 8
PART, SHARD, GAME_FILE = 20, 180, 7
LINK, LINK_SHARD, LINK_FILE, LINK_MOST = 150, 80, 75, 1080
SYMBOLS, GENERATOR, CODEGEN, MAC_LINK = 60, 20, 90, 15


def git(*args):
    return subprocess.run(['git', '-C', ROOT, *args], capture_output=True, text=True, check=True).stdout


def ninja_deps(path):
    with open(path, 'rb') as f:
        data = f.read()
    at = data.index(b'\n') + 5
    paths, found = [], {}
    while at + 4 <= len(data):
        size = struct.unpack_from('<I', data, at)[0]
        at += 4
        length = size & 0x7FFFFFFF
        if size >> 31:
            words = struct.unpack_from(f'<{length // 4}I', data, at)
            found[paths[words[0]]] = [paths[k] for k in words[3:]]
        else:
            paths.append(data[at:at + length - 4].rstrip(b'\0').decode())
        at += length
    return found


def ninja_times(path):
    found = {}
    with open(path, encoding='utf-8') as f:
        next(f)
        for line in f:
            row = line.split('\t')
            if len(row) == 5 and int(row[1]) > int(row[0]):
                found[row[3]] = (int(row[1]) - int(row[0])) / 1000
    return found


def objects(build, changed):
    folder = os.path.join(build, '')
    times = ninja_times(os.path.join(build, '.ninja_log'))
    root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(build)))) + '/'
    found = {}
    for one, deps in ninja_deps(os.path.join(build, '.ninja_deps')).items():
        for path in deps:
            path = path[len('/gtav-nx/'):] if path.startswith('/gtav-nx/') else os.path.normpath(os.path.join(folder, path)).removeprefix(root)
            if path in changed:
                found[one] = times.get(one, GAME_FILE)
                break
    return {one: seconds for one, seconds in found.items() if not re.search(r'banjo_hot_(shard|part)_|generated/', one)}


def new_sources(since):
    named = [line.split('\t') for line in git('diff', '--name-status', '--no-renames', since, '--', 'app/src', 'sdk/src').splitlines()]
    named += [('A', name) for name in git('ls-files', '--others', '--exclude-standard', '--', 'app/src', 'sdk/src').splitlines()]
    return [name for kind, name in named if kind in 'AD' and name.endswith(('.cpp', '.c'))]


def changed_codegen(built):
    before = json.load(open(os.path.join(built, 'app', 'generated', 'post_codegen.stamp'), encoding='utf-8'))['inputs'] \
        if os.path.isfile(os.path.join(built, 'app', 'generated', 'post_codegen.stamp')) else codegen_signature.parts(built)
    now = codegen_signature.parts(ROOT)
    return sorted(name for name in {*before, *now} if before.get(name) != now.get(name))


def codegen_seconds(changed):
    tools = {os.path.basename(name) for name in changed if name.startswith('tools/')}
    norms = codegen_times.norms().get('steps', {})
    again = sum(seconds for name, seconds in norms.items() if tools & set(codegen_cache.closure(name.split()[0] + '.py')))
    parts = [row['seconds'] for row in codegen_times.past(ROOT)
             if 0 < sum(how != 'cached' for _, how, _ in row['steps']) and sum(how == 'run' for _, how, _ in row['steps']) < 20]
    usual = statistics.median(parts[-7:]) if parts else CODEGEN
    generator = any(name.startswith(('sdk/src/codegen', 'sdk/include/rex/codegen', 'sdk/src/rexglue', 'app/config/renut_',
                                     'app/renut_', 'app/overrides')) for name in changed)
    return usual + again + (GENERATOR if generator else 0), again


def hot_pieces(diff, files, generated):
    names = set()
    for name, lines in diff.items():
        if name in OWN_LISTS or re.search(r'cpu/hot/\w*overrides\.h$', name):
            names |= {one for line in lines for one in NAMED.findall(line)}
    hot = os.path.join(generated, 'hot')
    shard_of = hot_shards.current(hot)
    named = names & set(shard_of)
    every = [name for name in files if re.search(r'cpu/(banjo_hot_(prelude|guest|common|card_runs)|hot/(banjo|blur|renut)_\w+)\.h$', name)]
    if every:
        return 96, 12, f'{os.path.basename(every[0])} is in every hot unit'
    return len(named), len({shard_of[name] for name in named}), f'{len(named)} hot copies' if named else ''


def minutes(seconds):
    return f'{seconds / 60:.0f} min' if seconds >= 90 else f'{seconds:.0f} s'


def main():
    ap = argparse.ArgumentParser(description='How long the Mac and the console build take after this copy\'s changes')
    ap.add_argument('--built', default=os.path.join(ROOT, '..', 'port'), help='the copy that is built already (default: ../port)')
    ap.add_argument('--since', help='the commit it was built from (default: its HEAD)')
    ap.add_argument('--mac', help='its Mac build folder (default: the newer of app/out/mac_all and app/out/mac)')
    a = ap.parse_args()
    built = os.path.abspath(a.built)
    since = a.since or subprocess.run(['git', '-C', built, 'rev-parse', 'HEAD'], capture_output=True, text=True, check=True).stdout.strip()
    files = set(git('diff', '--name-only', since).split()) | set(git('ls-files', '--others', '--exclude-standard').split())
    if not files:
        print(f'nothing changed since {since[:8]}')
        return
    diff = collections.defaultdict(list)
    name = ''
    for line in git('diff', '-U0', since, '--', 'app/src/cpu', 'app/config').split('\n'):
        if line.startswith('+++ '):
            name = line[6:]
        elif line[:1] in '+-' and not line.startswith('---'):
            diff[name].append(line)
    macs = [os.path.join(built, 'app', 'out', one) for one in ('mac_all', 'mac')]
    mac = a.mac or max((one for one in macs if os.path.isfile(one + '/.ninja_deps')), key=lambda one: os.path.getmtime(one + '/.ninja_log'))
    switch = os.path.join(built, 'app', 'out', 'switch-pgo-use')
    changed = changed_codegen(built)
    codegen, again = codegen_seconds(changed) if changed else (0, 0)
    parts, shards, why = hot_pieces(diff, files, os.path.join(built, 'app', 'generated'))
    mac_objects, switch_objects = objects(mac, files), objects(switch, files)
    added = new_sources(since)
    callers = CALLERS * GAME_FILE if changed and (parts or again) else 0
    mac_seconds = codegen + (sum(mac_objects.values()) + parts * PART + callers) / MAC_JOBS + MAC_LINK
    console = SYMBOLS + codegen + (sum(switch_objects.values()) + callers) / SWITCH_JOBS + shards * SHARD / min(SHARD_JOBS, max(1, shards)) + \
        (LINK_MOST if added else min(LINK_MOST, LINK + shards * LINK_SHARD + len(switch_objects) * LINK_FILE))
    print(f'{len(files)} files changed since {since[:8]}')
    print(f'the Mac: about {minutes(mac_seconds)}; the NRO: about {minutes(console)}')
    if changed:
        print(f'  code generation {minutes(codegen)}: {", ".join(changed[:5])}{" ..." if len(changed) > 5 else ""}')
    if again:
        print(f'    {minutes(again)} of it for steps whose scripts changed')
    if why:
        print(f'  hot code: {why}; {parts} of 96 parts on the Mac, {shards} of 12 shards for the Switch')
    for where, found in (('Mac', mac_objects), ('Switch', switch_objects)):
        if found:
            most = max(found, key=found.get)
            print(f'  {where}: {len(found)} other objects, {minutes(sum(found.values()))} of compiling, the longest {os.path.basename(most)}')
    if added:
        print(f'  a source file was added or removed, {os.path.basename(added[0])}: nothing of the last link is used again, {minutes(LINK_MOST)}')
    if any(name.startswith(('shaders/', 'app/thirdparty/reblue-XenosRecomp')) or '/shaders/' in name for name in files):
        print('  shaders changed: their translation and cache are 1 to 12 min more for the NRO')


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
import argparse
import collections
import filecmp
import json
import mmap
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
import direct_calls  # noqa: E402
import hot_shards  # noqa: E402
import localize_native  # noqa: E402

NAMED = re.compile(r'\b(8[23][0-9A-F]{6})\b')
ADDRESS = re.compile(r'(?<![0-9A-Fa-f])(8[23][0-9A-F]{6})(?![0-9A-Fa-f])')
OWN_LISTS = ('app/src/cpu/hot/localized_bulk.txt', 'app/src/cpu/hot/localized.txt', 'app/config/hot_shards.txt')
SHARD_OBJECT, PART_OBJECT, GAME_OBJECT = re.compile(r'banjo_hot_shard_\d+\.'), re.compile(r'banjo_hot_part_'), re.compile(r'generated/')
MAC_JOBS, SWITCH_JOBS, SHARD_JOBS = 5, 5, 2
PART, SHARD, GAME_FILE = 20, 90, 7
LINK, LINK_SHARD, LINK_FILE, LINK_MOST = 150, 80, 75, 960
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
                found[one] = PART if PART_OBJECT.search(one) else times.get(one, SHARD if SHARD_OBJECT.search(one) else GAME_FILE)
                break
    return found


def nro_commit(switch):
    path = os.path.join(switch, 'renut.nro')
    if not os.path.isfile(path):
        return ''
    with open(path, 'rb') as f, mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ) as data:
        found = re.search(rb'switch build ([0-9a-f]{7,40})', data)
        return found[1].decode() if found else ''


def of_kind(found, kind):
    return {one: seconds for one, seconds in found.items() if kind.search(one)}


def new_sources(since):
    named = [line.split('\t') for line in git('diff', '--name-status', '--no-renames', since, '--', 'app/src', 'sdk/src').splitlines()]
    named += [('A', name) for name in git('ls-files', '--others', '--exclude-standard', '--', 'app/src', 'sdk/src').splitlines()]
    return [name for kind, name in named if kind in 'AD' and name.endswith(('.cpp', '.c'))]


def generated_from(copy):
    path = os.path.join(copy, 'app', 'generated', 'post_codegen.stamp')
    if not os.path.isfile(path):
        return None
    with open(path, encoding='utf-8') as f:
        return json.load(f)['inputs']


def changed_codegen(built, now):
    before = generated_from(built) or codegen_signature.parts(built)
    return sorted(name for name in {*before, *now} if before.get(name) != now.get(name))


def code_files(copy):
    folder = os.path.join(copy, 'app', 'generated')
    return {os.path.relpath(one.path, copy): one for d in (folder, os.path.join(folder, 'hot')) for one in os.scandir(d)
            if one.name.endswith(('.cpp', '.h', '.inc'))}


def generated_changes(built, switch):
    now = code_files(ROOT)
    if built == ROOT:
        nro = os.path.join(switch, 'renut.nro')
        since = os.path.getmtime(nro) if os.path.isfile(nro) else 0
        return {name for name, one in now.items() if one.stat().st_mtime > since}
    before = code_files(built)
    return {name for name in {*before, *now}
            if name not in before or name not in now or not filecmp.cmp(before[name].path, now[name].path)}


def named_functions(text):
    text = re.sub(r'__imp__\w+', ' ', direct_calls.CodeOnly(text))
    return set(ADDRESS.findall(text)), set(ADDRESS.findall(localize_native.HOST_CALL.sub(' ', text)))


def named_anew(files, since):
    before, now = (set(), set()), (set(), set())
    for name in files:
        if not name.startswith(('app/src/', 'sdk/src/', 'sdk/include/')) or not name.endswith(direct_calls.CODE_SUFFIXES):
            continue
        old = subprocess.run(['git', '-C', ROOT, 'show', f'{since}:{name}'], capture_output=True, encoding='utf-8', errors='replace').stdout
        path = os.path.join(ROOT, name)
        new = open(path, encoding='utf-8', errors='replace').read() if os.path.isfile(path) else ''
        for sets, text in ((before, old), (now, new)):
            for all_of, found in zip(sets, named_functions(text)):
                all_of |= found
    return [old ^ new for old, new in zip(before, now)]


def callers(built, files, since):
    anywhere, replaced = named_anew(files, since)
    if not anywhere:
        return set(), set(), collections.Counter()
    call = re.compile(('(?:sub|n|f_sub)_(' + '|'.join(sorted(anywhere)) + r')\b').encode())
    game, hot, times = set(), set(), collections.Counter()
    for name, one in code_files(built).items():
        found = {m.decode() for m in call.findall(open(one.path, 'rb').read())}
        if '/hot/' not in name:
            if found and name.endswith('.cpp'):
                game.add(name)
        elif copy := re.search(r'/n_(\w+)\.h$', name):
            called = (found & replaced) - {copy[1]}
            times.update(called)
            if called:
                hot.add(name)
    return game, hot, times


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
    ap.add_argument('--since', help='the commit it was built from (default: its HEAD; in the built copy itself, the commit of its NRO)')
    ap.add_argument('--mac', help='its Mac build folder (default: the newer of app/out/mac_all and app/out/mac)')
    a = ap.parse_args()
    built = os.path.abspath(a.built)
    switch = os.path.join(built, 'app', 'out', 'switch-pgo-use')
    in_nro = nro_commit(switch) if built == ROOT else ''
    since = a.since or in_nro or subprocess.run(['git', '-C', built, 'rev-parse', 'HEAD'], capture_output=True, text=True, check=True).stdout.strip()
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
    now = codegen_signature.parts(ROOT)
    changed = changed_codegen(built, now)
    codegen, again = codegen_seconds(changed) if changed else (0, 0)
    parts, shards, why = hot_pieces(diff, files, os.path.join(built, 'app', 'generated'))
    generated = generated_from(ROOT) == now
    if generated:
        code, times = generated_changes(built, switch), {}
    else:
        game, hot, times = callers(built, files, since)
        code = game | hot
    mac_objects, switch_objects = objects(mac, files | code), objects(switch, files | code)
    shard_times = of_kind(switch_objects, SHARD_OBJECT)
    if generated:
        parts, shards, why = len(of_kind(mac_objects, PART_OBJECT)), len(shard_times), ''
        copies = sum(bool(re.search(r'/hot/n_\w+\.h$', name)) for name in code)
        if shards:
            why = f'{copies} copies differ in the generated code'
    elif times:
        parts, shards = 96, 12
        why = f'not generated yet, so all of it: our code names {", ".join(f"sub_{one}" for one, _ in times.most_common(3))} anew and hot copies call it'
    shard_seconds = sum(shard_times.values()) if len(shard_times) == shards else shards * SHARD
    game_files = of_kind(switch_objects, GAME_OBJECT)
    mac_game = of_kind(mac_objects, GAME_OBJECT)
    for found, *kinds in ((mac_objects, PART_OBJECT, GAME_OBJECT), (switch_objects, SHARD_OBJECT, GAME_OBJECT)):
        for kind in kinds:
            for one in of_kind(found, kind):
                del found[one]
    added = new_sources(since)
    mac_seconds = codegen + (sum(mac_objects.values()) + parts * PART + len(mac_game) * GAME_FILE) / MAC_JOBS + MAC_LINK
    console = SYMBOLS + codegen + (sum(switch_objects.values()) + sum(game_files.values())) / SWITCH_JOBS + \
        shard_seconds / min(SHARD_JOBS, max(1, shards)) + \
        (LINK_MOST if added else min(LINK_MOST, LINK + shards * LINK_SHARD + len({*switch_objects, *game_files}) * LINK_FILE))
    print(f'{len(files)} files changed since {since[:8]}')
    print(f'the Mac: about {minutes(mac_seconds)}; the NRO: about {minutes(console)}')
    if changed:
        print(f'  code generation {minutes(codegen)}: {", ".join(changed[:5])}{" ..." if len(changed) > 5 else ""}')
    if again:
        print(f'    {minutes(again)} of it for steps whose scripts changed')
    if why:
        print(f'  hot code: {why}; {parts} of 96 parts on the Mac, {shards} of 12 shards for the Switch, {minutes(shard_seconds / min(SHARD_JOBS, max(1, shards)))} of the NRO')
    if game_files:
        print(f'  game code: {len(game_files)} files')
    if in_nro and git('rev-parse', in_nro) != git('rev-parse', since):
        print(f'  the NRO here is of {in_nro[:8]}, not of {since[:8]}: hot and game code are counted from it')
    if changed and not generated:
        print('  for the exact hot code generate first: tools/mac/build_app.sh --target renut_codegen, then ask again')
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

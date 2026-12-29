#!/usr/bin/env python3
import argparse
import ast
import concurrent.futures
import fcntl
import functools
import hashlib
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time

try:
    from compression import zstd
except ImportError:
    zstd = None

import codegen_signature
import source_facts

TOOLS = os.path.dirname(os.path.abspath(__file__))
GEN = 'app/generated'
PRODUCTS = ('out/leaf_live_out.json', 'out/reg_liveness.json', 'out/localize_index.json', 'out/closure_left.json')
PRODUCT_FOLDERS = ('out/cpu_aggressive_proofs',)
IMAGE = re.compile(r'out/renut_image(\.\w+)?\.bin$')
UNTRACKED = {'codegen.build.stamp', 'codegen.stamp', 'codegen.d', 'codegen.times.json', '.content_mtimes.json',
             'post_codegen.stamp', 'post_codegen.tools', 'post_codegen.pch', 'codegen_flavor.txt', 'rexglue.cmake'}
UNIT = re.compile(r'app/generated/(?:\w+_(recomp)\.\d+\.cpp|hot/n_\w+\.(h|blocks\.json))$')
LOCAL_LIST = os.path.join(TOOLS, 'post_codegen_local.json')
LOCAL_SHARE = 0.4
KEEP_RUNS = 4
KEEP_DAYS = 14
LIMIT_GB = float(os.environ.get('CODEGEN_CACHE_GB') or 12)
QUIET_ENV = {'CODEGEN_CACHE', 'CODEGEN_STEP', 'CODEGEN_CACHE_GB'} | codegen_signature.PATH_ENV
FORMAT = 'codegen-cache-1'


def untracked(name):
    return name in UNTRACKED or os.path.basename(name).startswith('.')


class Broken(Exception):
    pass


def digest(data):
    return hashlib.sha256(data).hexdigest()[:40]


def digest_of(value):
    return digest(json.dumps(value, sort_keys=True).encode())


@functools.lru_cache(maxsize=None)
def imports(name):
    path = os.path.join(TOOLS, name)
    if not name.endswith('.py'):
        return ()
    there = {entry.name for entry in os.scandir(TOOLS) if entry.is_file()}
    rules = codegen_signature.rules_of(TOOLS, name)
    found = set()
    for node in ast.walk(ast.parse(open(path, 'rb').read())):
        if isinstance(node, ast.Import):
            found.update(a.name.split('.')[0] + '.py' for a in node.names)
        elif isinstance(node, ast.ImportFrom) and node.module and not node.level:
            found.add(node.module.split('.')[0] + '.py')
        elif isinstance(node, ast.Constant) and isinstance(node.value, str):
            found.add(node.value)
    return tuple(sorted(found & there | set(rules)))


@functools.lru_cache(maxsize=None)
def closure(name):
    seen, todo = set(), [name]
    while todo:
        one = todo.pop()
        if one not in seen:
            seen.add(one)
            todo += imports(one)
    return tuple(sorted(seen))


@functools.lru_cache(maxsize=None)
def closure_digest(name):
    return digest_of([(one, codegen_signature.text_digest(os.path.join(TOOLS, one))) for one in closure(name)])


@functools.lru_cache(maxsize=None)
def closure_env(name):
    names = set()
    for one in closure(name):
        if one.endswith('.py'):
            names.update(codegen_signature.ENV.findall(open(os.path.join(TOOLS, one), encoding='utf-8', errors='ignore').read()))
    return tuple(sorted(names - QUIET_ENV))


class Blobs:
    def __init__(self, folder):
        self.folder = folder
        for k in range(256):
            os.makedirs(os.path.join(folder, '%02x' % k), exist_ok=True)

    def path(self, name):
        return os.path.join(self.folder, name[:2], name[2:])

    def put(self, path):
        data = open(path, 'rb').read()
        name = digest(data)
        blob = self.path(name)
        if not os.path.exists(blob):
            fd, temp = tempfile.mkstemp(dir=self.folder)
            with os.fdopen(fd, 'wb') as f:
                f.write(zstd.compress(data, level=1))
            os.replace(temp, blob)
        return name

    def write(self, name, path):
        try:
            data = zstd.decompress(open(self.path(name), 'rb').read())
        except (OSError, zstd.ZstdError) as error:
            raise Broken(f'{name} of {path}: {error}') from None
        if digest(data) != name:
            raise Broken(f'{name} of {path}: damaged')
        with open(path, 'wb') as f:
            f.write(data)


class Tree:
    def __init__(self, root, blobs, threads):
        self.root, self.blobs, self.threads = root, blobs, threads
        self.stats, self.disk, self.state = {}, {}, {}

    def tracked(self, name):
        if name.startswith(GEN + '/'):
            return not untracked(name[len(GEN) + 1:])
        return name in PRODUCTS or bool(IMAGE.match(name)) or name.startswith(tuple(f + '/' for f in PRODUCT_FOLDERS))

    def scan(self):
        found = {}

        def walk(folder):
            try:
                entries = list(os.scandir(os.path.join(self.root, folder)))
            except FileNotFoundError:
                return
            for entry in entries:
                name = f'{folder}/{entry.name}'
                if entry.is_dir():
                    walk(name)
                elif self.tracked(name):
                    s = entry.stat()
                    found[name] = (s.st_mtime_ns, s.st_ctime_ns, s.st_size, s.st_ino)

        for folder in (GEN, *PRODUCT_FOLDERS):
            walk(folder)
        out = os.path.join(self.root, 'out')
        for name in os.listdir(out) if os.path.isdir(out) else ():
            name = 'out/' + name
            if self.tracked(name) and os.path.isfile(os.path.join(self.root, name)):
                s = os.stat(os.path.join(self.root, name))
                found[name] = (s.st_mtime_ns, s.st_ctime_ns, s.st_size, s.st_ino)
        return found

    def read_disk(self):
        now = self.scan()
        changed = [name for name in now if self.stats.get(name) != now[name]]
        digests = self.threads.map(lambda name: self.blobs.put(os.path.join(self.root, name)), changed)
        self.disk = {name: self.disk[name] for name in now if name in self.disk}
        self.disk.update(zip(changed, digests))
        self.stats = now

    def write_disk(self, names=None):
        names = set(self.state) | set(self.disk) if names is None else names
        stale = [name for name in names if self.state.get(name) != self.disk.get(name)]

        def write(name):
            path = os.path.join(self.root, name)
            if name not in self.state:
                os.remove(path)
                return
            os.makedirs(os.path.dirname(path), exist_ok=True)
            self.blobs.write(self.state[name], path)

        list(self.threads.map(write, stale))
        for name in stale:
            if name in self.state:
                s = os.stat(os.path.join(self.root, name))
                self.stats[name] = (s.st_mtime_ns, s.st_ctime_ns, s.st_size, s.st_ino)
                self.disk[name] = self.state[name]
            else:
                self.stats.pop(name, None)
                self.disk.pop(name, None)
        return len(stale)

    def folder_digest(self, folder, units):
        depth = folder.count('/') + 1
        return digest_of(sorted({name.split('/')[depth] for name in self.state
                                 if name.startswith(folder + '/') and (units or not UNIT.match(name))}))


class Sources:
    def __init__(self, root, cache):
        self.root, self.cache = root, cache
        self.digests, self.facts = {}, {}
        self.names = ()

    def outside(self, name):
        path = os.path.join(self.root, name)
        if name not in self.digests:
            if name in codegen_signature.LINES_ONLY:
                self.digests[name] = 'lines ' + codegen_signature.lines_digest(self.root, name)
            elif os.path.isdir(path):
                listed = sorted(e.name for e in os.scandir(path) if e.is_file() or scanned_folder(name)) if name.endswith('/') else []
                self.digests[name] = 'folder ' + digest_of(listed)
            elif os.path.exists(path):
                self.digests[name] = digest(open(path, 'rb').read())
            else:
                self.digests[name] = 'absent'
        return self.digests[name]

    def fact(self, name):
        if name not in self.facts:
            self.facts[name] = source_facts.value(self.root, name) if name in source_facts.FACTS else 'unknown'
        return self.facts[name]

    @functools.cached_property
    def scanned(self):
        return codegen_signature.scanned(self.root, self.cache, self.names)


def scanned_folder(name):
    return any((name + '/').startswith(folder + '/') for folder in codegen_signature.SCANNED)


class Trace:
    IGNORED = tuple(os.path.realpath(p) + '/' for p in {sys.prefix, sys.base_prefix, sys.exec_prefix}) + \
        tuple(p + '/' for p in {sys.prefix, sys.base_prefix, sys.exec_prefix}) + ('/dev/', '/opt/homebrew/', '/usr/', '/etc/')

    def __init__(self, path, tree, tool, cache):
        self.reads, self.folders, self.outside = set(), set(), set()
        self.written, self.facts, sources = set(), set(), set()
        self.scans = False
        self.trouble = ''
        temp = tuple({tempfile.gettempdir() + '/', os.path.realpath(tempfile.gettempdir()) + '/', cache + '/'})
        root = tree.root + '/'
        own = {'tools/' + one for one in closure(tool)}
        for line in open(path, encoding='utf-8'):
            kind, name = line.rstrip('\n').split('\t', 1)
            if kind == 'x':
                self.trouble = f'it starts {name}'
                continue
            if kind == 'f':
                self.facts.add(name)
                continue
            if not name.startswith(root):
                if name + '/' != root and not name.startswith(self.IGNORED + temp):
                    if kind == 'w':
                        self.trouble = f'it writes {name}'
                    self.outside.add(name + '/' if kind == 'l' else name)
                continue
            name = name[len(root):]
            if name in own or '__pycache__' in name or name == 'tools' or name.startswith('out/venv/'):
                continue
            if name.endswith('.tmp') and tree.tracked(name[:-len('.tmp')]):
                continue
            if tree.tracked(name):
                if kind == 'w':
                    self.written.add(name)
                elif kind != 'l' and name not in self.written:
                    self.reads.add(name)
            elif name == GEN or name.startswith(GEN + '/') or name in PRODUCT_FOLDERS or \
                    name.startswith(tuple(f + '/' for f in PRODUCT_FOLDERS)):
                if kind == 'l':
                    self.folders.add(name)
                elif name.startswith(GEN + '/') and untracked(name[len(GEN) + 1:]):
                    self.trouble = f'it touches {name}'
            elif kind == 'w':
                self.trouble = f'it writes {name}'
            elif scanned_folder(name) and (kind == 'l' or not name.endswith(codegen_signature.DATA)):
                sources.add(name + '/' if kind == 'l' else name)
            else:
                self.outside.add(name + '/' if kind == 'l' else name)
        if not self.facts:
            self.scans = bool(sources)
            return
        self.outside |= sources
        for name in sorted(sources):
            if os.path.isfile(os.path.join(tree.root, name)) and not codegen_signature.watched(name):
                self.trouble = f'it reads {name}, which codegen_signature.py does not watch'


class Cache:
    def __init__(self, root, folder):
        self.root, self.folder = root, folder
        os.makedirs(os.path.join(folder, 'steps'), exist_ok=True)
        self.lock = open(os.path.join(folder, 'lock'), 'w')
        fcntl.flock(self.lock, fcntl.LOCK_EX)
        self.threads = concurrent.futures.ThreadPoolExecutor(min(8, os.cpu_count() or 1))
        self.tree = Tree(root, Blobs(os.path.join(folder, 'blobs')), self.threads)
        self.sources = Sources(root, folder)
        self.local = json.load(open(LOCAL_LIST, encoding='utf-8')) if os.path.isfile(LOCAL_LIST) else {}
        self.times, self.steps, self.first, self.why = [], [], {}, ''

    def record_path(self, key):
        return os.path.join(self.folder, 'steps', key + '.json')

    def load(self, key):
        try:
            record = json.load(open(self.record_path(key), encoding='utf-8'))
        except (OSError, ValueError):
            return {'runs': []}
        return record if record.get('format') == FORMAT else {'runs': []}

    def save(self, key, record):
        record['format'] = FORMAT
        record['runs'] = record['runs'][:KEEP_RUNS]
        temp = f'{self.record_path(key)}.{os.getpid()}'
        with open(temp, 'w', encoding='utf-8') as f:
            json.dump(record, f)
        os.replace(temp, self.record_path(key))

    def generate(self, generator, make):
        tree = self.tree
        tree.read_disk()
        partition = f'{GEN}/codegen.partition.json'
        inputs = self.generator_inputs(generator)
        key = digest_of(['generator', FORMAT, inputs, tree.disk.get(partition)]) if inputs else None
        record = self.load(key) if key else {'runs': []}
        start = time.monotonic()
        if record['runs']:
            tree.state = dict(record['runs'][0]['state'])
            record['runs'][0]['used'] = time.time()
            self.save(key, record)
            self.note(0, 'the generator', 'cached', start)
        else:
            make()
            tree.read_disk()
            outputs = json.load(open(os.path.join(self.root, GEN, 'codegen.stamp'), encoding='utf-8'))['outputs']
            keep = {f'{GEN}/{name}' for name in outputs} | {name for name in tree.disk if IMAGE.match(name)}
            tree.state = {name: one for name, one in tree.disk.items() if name in keep}
            inputs = self.generator_inputs(generator)
            if inputs:
                key = digest_of(['generator', FORMAT, inputs, tree.state.get(partition)])
                self.save(key, {'runs': [{'state': tree.state, 'used': time.time()}]})
            self.note(0, 'the generator', 'run', start)
        init = [name for name in tree.state if name.endswith('_init.cpp')]
        self.show(*init, *(name for name in tree.state if name.endswith('_pch.h') or IMAGE.match(name)))
        self.first = dict(tree.state)
        self.sources.names = tuple(sorted({n for name in init for n in codegen_signature.named(os.path.join(self.root, name))}))

    def generator_inputs(self, generator):
        try:
            paths = codegen_signature.codegen_inputs(self.root)
        except (OSError, IndexError):
            return None
        assets = os.path.join(self.root, 'app', 'assets')
        paths += [f'app/assets/{name}' for name in sorted(os.listdir(assets)) if name.endswith(('.xex', '.xexp'))]
        env = {name: value for name, value in os.environ.items() if name.startswith(('REXGLUE_', 'REX_')) and name not in QUIET_ENV}
        return [digest(open(generator, 'rb').read()), sorted((p, self.sources.outside(p)) for p in set(paths)), sorted(env.items())]

    def show(self, *names):
        self.tree.write_disk(names)

    def write(self):
        return self.tree.write_disk()

    def finish(self):
        self.write()
        with open(last_run(self.folder, self.root), 'w', encoding='utf-8') as f:
            json.dump({'state': self.first, 'names': self.sources.names, 'steps': self.steps}, f)

    def exists(self, path):
        return os.path.relpath(path, self.root) in self.tree.state

    def copy(self, source, target):
        self.steps.append(['copy', source, target])
        self.tree.state[os.path.relpath(target, self.root)] = self.tree.state[os.path.relpath(source, self.root)]

    def text(self, pattern):
        return digest_of(sorted((name, one) for name, one in self.tree.state.items() if re.fullmatch(pattern, name)))

    def step_key(self, args):
        tool = os.path.basename(args[0])
        env = {name: os.environ[name] for name in closure_env(tool) if name in os.environ}
        return digest_of([FORMAT, sys.version, tool, closure_digest(tool), [a.replace(self.root, '{root}') for a in args[1:]],
                          sorted(env.items())])

    def outside(self, record):
        found = [(name, self.sources.outside(name)) for name in record['outside']]
        found += [('fact ' + name, self.sources.fact(name)) for name in record.get('facts', ())]
        return found + [('scanned', self.sources.scanned)] if record['scans'] else found

    def inputs(self, record, names):
        state = self.tree.state
        return digest_of([self.outside(record), [(name, state.get(name)) for name in names],
                          [(name, self.tree.folder_digest(name, 'files' not in record)) for name in record['folders']]])

    def apply(self, out):
        for name, one in out.items():
            if one is None:
                self.tree.state.pop(name, None)
            else:
                self.tree.state[name] = one

    def units(self, record):
        kinds = set(record['units'])
        return sorted(name for name in self.tree.state if (m := UNIT.match(name)) and (m.group(1) or m.group(2)) in kinds)

    def tree_name(self, path):
        name = os.path.relpath(path, self.root) if path.startswith(self.root + '/') else ''
        return name if name == GEN or name in PRODUCT_FOLDERS or name and self.tree.tracked(name) else ''

    def unmovable(self, args, run):
        given = [name for a in args if (name := self.tree_name(a))]
        mixed = [name for name in run['out'] if UNIT.match(name)]
        if mixed:
            return f'it makes {mixed[0]}'
        for name in (*run['names'], *run['out'], *run['folders'], *run.get('files', ())):
            if not any(name == one or name.startswith(one + '/') for one in given):
                return f'it finds {name.split()[0]} by itself'
        return ''

    def is_local(self, tool):
        return self.local.get(tool) == closure_digest(tool)

    def run(self, n, args):
        tool = os.path.basename(args[0])
        name = f'{tool} {" ".join(a for a in args[1:] if a.startswith("--"))}'
        self.steps.append(list(args))
        start = time.monotonic()
        key = self.step_key(args)
        record = self.load(key)
        local = self.is_local(tool)
        for run in record['runs']:
            if bool(run.get('files') is not None) != local:
                continue
            if self.inputs(run, run['names']) != run['inputs']:
                continue
            missing = [] if not local else [u for u in self.units(run) if f'{u} {self.tree.state[u]}' not in run['files']]
            if missing:
                found = self.run_part(args, run, missing)
                if found is None:
                    continue
                run['files'].update(found)
            if local:
                state = self.tree.state
                out = {u: run['files'][f'{u} {state[u]}'] for u in self.units(run)}
                self.apply(out)
            self.apply(run['out'])
            run['used'] = time.time()
            record['runs'].remove(run)
            record['runs'].insert(0, run)
            self.save(key, record)
            return self.note(n, name, f'{len(missing)} files' if missing else 'cached', start)
        run = self.run_whole(args, key, local)
        if run:
            record['runs'].insert(0, run)
            self.save(key, record)
        return self.note(n, name, 'run', start)

    def call(self, args, key, trace=None):
        env = dict(os.environ, PYTHONHASHSEED='0', CODEGEN_CACHE=self.folder, CODEGEN_STEP=key)
        prefix = [os.path.join(TOOLS, 'codegen_trace.py'), trace] if trace else []
        return subprocess.run([sys.executable, *prefix, *args], cwd=self.root, env=env,
                              **({} if trace else {'stdout': subprocess.PIPE, 'stderr': subprocess.STDOUT}))

    def run_whole(self, args, key, local):
        tree = self.tree
        tool = os.path.basename(args[0])
        self.write()
        before = dict(tree.state)
        with tempfile.TemporaryDirectory() as temp:
            path = os.path.join(temp, 'trace')
            open(path, 'w').close()
            result = self.call(args, key, path)
            if result.returncode:
                sys.exit(f'post_codegen: {tool} failed ({result.returncode})')
            trace = Trace(path, tree, tool, self.folder)
        tree.read_disk()
        tree.state = dict(tree.disk)
        out = {name: tree.state.get(name) for name in set(before) | set(tree.state) if before.get(name) != tree.state.get(name)}
        if trace.trouble:
            print(f'post_codegen: {tool} is run every time: {trace.trouble}', flush=True)
            return None
        run = {'outside': sorted(trace.outside), 'scans': trace.scans, 'facts': sorted(trace.facts), 'folders': sorted(trace.folders), 'used': time.time(),
               'units': sorted({m.group(1) or m.group(2) for name in trace.reads if (m := UNIT.match(name))})}
        after, tree.state = tree.state, before
        if local:
            units = self.units(run)
            run['names'] = sorted(name for name in trace.reads if not UNIT.match(name))
            run['files'] = {f'{u} {before[u]}': after.get(u) for u in units}
            run['out'] = {name: one for name, one in out.items() if name not in set(units)}
            local = not self.unmovable(args, run)
        if not local:
            run.pop('files', None)
            run['names'] = sorted(trace.reads)
            run['out'] = out
        run['inputs'] = self.inputs(run, run['names'])
        tree.state = after
        return run

    def whole(self, why):
        self.why = why
        return None

    def run_part(self, args, run, missing, share=LOCAL_SHARE):
        units = self.units(run)
        if len(missing) > max(1, share * len(units)):
            return self.whole('most files changed')
        state, blobs = self.tree.state, self.tree.blobs
        known = [u for u in units if u not in set(missing) and f'{u} {state[u]}' in run['files']]
        kinds = {UNIT.match(u).group(1) or UNIT.match(u).group(2) for u in missing}
        extra = []
        for kind in run['units']:
            of_kind = [u for u in known if (UNIT.match(u).group(1) or UNIT.match(u).group(2)) == kind]
            if kind not in kinds and of_kind:
                extra.append(min(of_kind, key=lambda u: os.path.getsize(blobs.path(state[u]))))
        with tempfile.TemporaryDirectory(prefix='codegen-part-') as temp:
            temp = os.path.realpath(temp)
            there = {name: state[name] for name in {*run['names'], *missing, *extra} if name in state}
            for name in there:
                os.makedirs(os.path.dirname(os.path.join(temp, name)), exist_ok=True)
            list(self.threads.map(lambda name: blobs.write(there[name], os.path.join(temp, name)), there))
            os.makedirs(os.path.join(temp, GEN, 'hot'), exist_ok=True)
            moved = [os.path.join(temp, name) if (name := self.tree_name(a)) else a for a in args]
            result = self.call(moved, '')
            if result.returncode:
                return self.whole(f'it stops: {result.stdout.decode(errors="replace").strip()[-200:]}')
            made = {}
            for folder, _, names in os.walk(temp):
                for name in names:
                    path = os.path.join(folder, name)
                    made[os.path.relpath(path, temp)] = path
            made = dict(zip(made, self.threads.map(blobs.put, made.values())))
        for u in extra:
            if made.get(u) != run['files'][f'{u} {state[u]}']:
                return self.whole(f'{u} comes out different')
        for name in (set(made) | set(there)) - set(missing) - set(extra):
            if made.get(name) != run['out'].get(name, there.get(name)):
                return self.whole(f'{name} comes out different')
        for name, one in run['out'].items():
            if name not in there and made.get(name) != one:
                return self.whole(f'{name} comes out different')
        return {f'{u} {state[u]}': made.get(u) for u in missing}

    def recorded(self, args):
        for run in self.load(self.step_key(args))['runs']:
            if self.inputs(run, run['names']) == run['inputs'] and \
                    all(f'{u} {self.tree.state[u]}' in run.get('files', {}) for u in self.units(run) if 'files' in run):
                return run
        raise SystemExit(f'codegen_cache: no result of {os.path.basename(args[0])} for this tree: generate the code first')

    def split(self, run):
        state = self.tree.state
        units = [name for name in run['names'] if UNIT.match(name) and name in state]
        files = {f'{u} {state[u]}': run['out'].get(u, state[u]) for u in units}
        run = dict(run, files=files, names=[name for name in run['names'] if not UNIT.match(name)],
                   out={name: one for name, one in run['out'].items() if f'{name} {state.get(name)}' not in files})
        run['inputs'] = self.inputs(run, run['names'])
        return run

    def replay(self, args):
        run = self.recorded(args)
        state = self.tree.state
        self.apply({u: run['files'][f'{u} {state[u]}'] for u in self.units(run)} if 'files' in run else {})
        self.apply(run['out'])

    def audit(self, args):
        tool = os.path.basename(args[0])
        state = dict(self.tree.state)
        run = self.recorded(args)
        if 'files' not in run:
            run = self.split(run)
        units = self.units(run)
        after = {**{u: run['files'][f'{u} {state[u]}'] for u in units}, **run['out']}
        local = 'whole'
        self.why = 'it reads no file of the game code' if not units else self.unmovable(args, run)
        if not self.why:
            mixed = random.Random(tool).sample(units, len(units))
            local = 'local'
            for part in (mixed[::2], mixed[1::2], mixed[:3]):
                found = self.run_part(args, run, part, 1)
                bad = [] if found is None else [u for u in part if found[f'{u} {state[u]}'] != after[u]]
                if found is None or bad:
                    self.why = f'{len(bad)} files come out different, {bad[0]}' if bad else self.why
                    local = 'whole'
                    break
        if local == 'local':
            key = self.step_key(args)
            record = self.load(key)
            record['runs'] = [run] + [one for one in record['runs'] if one.get('files') is not None and one['inputs'] != run['inputs']]
            self.save(key, record)
        self.apply(after)
        return local

    def note(self, n, name, how, start):
        seconds = time.monotonic() - start
        self.times.append((name, how, seconds))
        print(f'post_codegen: step #{n} {name} {how}, {seconds:.1f} s', flush=True)
        return how

    def summary(self):
        kinds = {'run': [], 'cached': [], 'part': []}
        for name, how, seconds in self.times:
            kinds[how if how in kinds else 'part'].append(seconds)
        return (f'{len(kinds["run"])} steps run ({sum(kinds["run"]):.0f} s), {len(kinds["part"])} on their changed files only '
                f'({sum(kinds["part"]):.0f} s), {len(kinds["cached"])} taken from the cache ({sum(kinds["cached"]):.0f} s)')

    def clean(self):
        mark = os.path.join(self.folder, 'cleaned')
        if os.path.exists(mark) and time.time() - os.path.getmtime(mark) < 86400:
            return
        steps = os.path.join(self.folder, 'steps')
        records = []
        for name in os.listdir(steps):
            path = os.path.join(steps, name)
            try:
                record = json.load(open(path, encoding='utf-8'))
                used = max(run['used'] for run in record['runs'])
            except (OSError, ValueError, KeyError):
                os.remove(path)
                continue
            names = set()
            for run in record['runs']:
                for part in ('state', 'out', 'files'):
                    names.update(one for one in (run.get(part) or {}).values() if one)
            records.append((used, path, names))
        blobs = {}
        for folder, _, names in os.walk(self.tree.blobs.folder):
            for name in names:
                path = os.path.join(folder, name)
                blobs[os.path.basename(folder) + name] = path
        size = {name: os.path.getsize(path) for name, path in blobs.items()}
        kept, total = set(self.tree.state.values()), 0
        for used, path, names in sorted(records, reverse=True):
            fresh = names - kept
            weight = sum(size.get(name, 0) for name in fresh)
            if time.time() - used > KEEP_DAYS * 86400 or total + weight > LIMIT_GB * 2 ** 30:
                os.remove(path)
                continue
            kept |= fresh
            total += weight
        for name, path in blobs.items():
            if name not in kept:
                os.remove(path)
        memo = os.path.join(self.folder, 'memo')
        for folder, _, names in os.walk(memo, topdown=False):
            for name in names:
                path = os.path.join(folder, name)
                if time.time() - os.path.getmtime(path) > KEEP_DAYS * 86400:
                    os.remove(path)
            if folder != memo and not os.listdir(folder):
                os.rmdir(folder)
        open(mark, 'w').close()


def last_run(folder, root):
    return os.path.join(folder, 'last-' + digest(root.encode()) + '.json')


def audit(root, only):
    cache = connect(root)
    try:
        last = json.load(open(last_run(cache.folder, root), encoding='utf-8'))
    except OSError:
        raise SystemExit('codegen_cache: no finished generation of this copy in the cache') from None
    cache.tree.state = last['state']
    cache.sources.names = tuple(last['names'])
    found = {}
    for args in last['steps']:
        tool = os.path.basename(args[0])
        if args[0] == 'copy':
            cache.copy(*args[1:])
            continue
        start = time.monotonic()
        if tool not in only if only else cache.is_local(tool):
            cache.replay(args)
            continue
        kind = cache.audit(args)
        found[tool] = kind if found.get(tool) != 'whole' else 'whole'
        print(f'{tool}: {kind}, {time.monotonic() - start:.1f} s{", " + cache.why if kind == "whole" else ""}', flush=True)
    known = {tool: one for tool, one in cache.local.items() if tool not in found and (only or cache.is_local(tool))}
    known.update({tool: closure_digest(tool) for tool, kind in found.items() if kind == 'local'})
    with open(LOCAL_LIST, 'w', encoding='utf-8') as f:
        json.dump(known, f, indent=0, sort_keys=True)
        f.write('\n')
    print(f'{len(known)} of {len({os.path.basename(args[0]) for args in last["steps"]})} tools work on each file alone: '
          f'{os.path.relpath(LOCAL_LIST, root)}')


def compare(first, second):
    trees = []
    for gen in (first, second):
        found = {}
        for folder, _, names in os.walk(gen):
            for name in names:
                path = os.path.join(folder, name)
                if not untracked(os.path.relpath(path, gen)):
                    with open(path, 'rb') as f:
                        found[os.path.relpath(path, gen)] = digest(f.read())
        trees.append(found)
    different = sorted(name for name in {*trees[0], *trees[1]} if trees[0].get(name) != trees[1].get(name))
    if different:
        raise SystemExit(f'DIFFERENT: {len(different)} of {len(trees[1])} files, {", ".join(different[:8])}')
    print(f'the same: {len(trees[0])} files, byte for byte')


def available():
    return zstd is not None and bool(os.environ.get('CODEGEN_CACHE'))


def connect(root):
    folder = os.path.abspath(os.environ['CODEGEN_CACHE'])
    os.makedirs(folder, exist_ok=True)
    return Cache(root, folder)


def main():
    ap = argparse.ArgumentParser(description='The cache of the post-codegen steps')
    ap.add_argument('--root', default=os.path.dirname(TOOLS))
    ap.add_argument('--audit', nargs='*', metavar='TOOL', help='find the tools whose result for a file needs no other file, among '
                                                               'those that changed since the last audit (or these)')
    ap.add_argument('--compare', nargs=2, metavar='TREE', help='compare two generated trees byte for byte')
    a = ap.parse_args()
    if a.compare:
        compare(*a.compare)
        return
    if not available():
        raise SystemExit('codegen_cache: set CODEGEN_CACHE to the folder of the cache (and use Python 3.14 or later)')
    if a.audit is not None:
        audit(os.path.abspath(a.root), a.audit)


def forget():
    shutil.rmtree(os.path.join(os.path.abspath(os.environ['CODEGEN_CACHE']), 'steps'), ignore_errors=True)


if __name__ == '__main__':
    main()

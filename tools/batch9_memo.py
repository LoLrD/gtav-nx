#!/usr/bin/env python3
import array
import collections
import functools
import gc
import glob
import hashlib
import importlib.util
import multiprocessing
import os
import pickle
import re
import sys
import tempfile
import time
import traceback

try:
    from compression import zstd
except ImportError:
    zstd = None

import batch9_tables
import codegen_batch9 as step
import codegen_signature
import source_facts

FORMAT = 'batch9-memo-1'
KEEP_DAYS = 14
KEEP_RUNS = 4
KEEP_FORMS = 3
KEEP_ANSWERS = 3
LIMIT_GB = 2
WITNESSES = 3
TRIES = 8
LEVEL = 6
WHOLE = '*'
ABSENT = 'absent'
STARTS = {'all', 'asks', 'cut'}
TOOLS = os.path.dirname(os.path.abspath(__file__))
COPY = re.compile(r'app/generated/hot/n_\w+\.h$')
ADDRESS = re.compile(r'[0-9A-F]{8}$')
WORDS = re.compile(rb'(?<![0-9A-Fa-f])[0-9A-F]{8}(?![0-9A-Fa-f])')
UNLISTED = re.compile(r'\.|post_codegen|codegen|rexglue\.cmake$')
OUTER = {'batch9_memo.py', 'codegen_cache.py', 'codegen_signature.py', 'codegen_trace.py'}
BASE = ('batch9_tables.py', 'codegen_batch9.py', 'file_pool.py', 'line_reader.py', 'named_functions.py', 'reset_guard.py', 'source_facts.py')
QUIET_ENV = {'RENUT_CODEGEN_BATCH9' + name for name in ('', '_OFF', '_JOBS', '_GB', '_IMAGE', '_MEMO', '_RULES')} | {'CODEGEN_CACHE', 'POST_CODEGEN_JOBS', 'RENUT_POST_CODEGEN_STRICT'}
PREFIXES = tuple(os.path.realpath(p) + '/' for p in {sys.prefix, sys.base_prefix, sys.exec_prefix}) + ('/dev/', '/usr/', '/etc/', '/opt/homebrew/')


def digest(data):
    return hashlib.blake2b(data, digest_size=16).digest()


def written(value):
    if isinstance(value, dict):
        return 'dict', [(written(k), written(v)) for k, v in value.items()]
    if isinstance(value, (set, frozenset)):
        return 'set', [written(v) for v in value]
    if isinstance(value, (list, tuple)):
        return 'list', [written(v) for v in value]
    return value


def digest_of(value):
    return digest(repr(written(value)).encode('utf-8', 'surrogateescape'))


def patch(old, new):
    return None if old == new else zstd.compress(new, level=LEVEL, zstd_dict=zstd.ZstdDict(old, is_raw=True).as_prefix if len(old) > 8 else None)


def patched(old, change):
    return old if change is None else zstd.decompress(change, zstd_dict=zstd.ZstdDict(old, is_raw=True).as_prefix if len(old) > 8 else None)


def address(key):
    key = key[-1] if isinstance(key, tuple) and key else key
    found = ADDRESS.search(key) if isinstance(key, str) else None
    return found.group() if found else ''


class Table:
    def __init__(self, of, where, ask):
        self._of, self._where, self._ask = of, where, ask

    def answer(self, key):
        if key == WHOLE:
            return self._of
        if isinstance(self._of, dict):
            return self._of.get(key, ABSENT)
        return key in self._of

    def get(self, key, other=None):
        self._ask(self._where, key)
        return self._of.get(key, other)

    def __getitem__(self, key):
        self._ask(self._where, key)
        return self._of[key]

    def __contains__(self, key):
        self._ask(self._where, key)
        return key in self._of

    def _whole(self):
        self._ask(self._where, WHOLE)
        return self._of

    def __bool__(self):
        return bool(self._whole())

    def __len__(self):
        return len(self._whole())

    def __iter__(self):
        return iter(self._whole())

    def keys(self):
        return self._whole().keys()

    def values(self):
        return self._whole().values()

    def items(self):
        return self._whole().items()


class Notes:
    current = None
    hooked = False

    def __init__(self, root):
        self.root, self.rules = root + '/', os.path.abspath(step.RULES) + '/'
        self.ignored = PREFIXES + tuple({tempfile.gettempdir() + '/', os.path.realpath(tempfile.gettempdir()) + '/'})
        if os.environ.get('CODEGEN_CACHE'):
            self.ignored += (os.path.abspath(os.environ['CODEGEN_CACHE']) + '/',)
        self.quiet = 1
        self.begin({})
        self.listen()

    def begin(self, start):
        self.start, self.words = start, {}
        self.reads, self.common, self.asks, self.tables = set(), set(), collections.defaultdict(set), {}
        self.copy, self.first, self.late = None, True, ''

    def listen(self):
        Notes.current = self
        if Notes.hooked:
            return
        Notes.hooked = True
        stat = os.stat

        def hook(event, args):
            notes = Notes.current
            if event == 'codegen.fact':
                if args[0] and not notes.quiet:
                    notes.reads.add(('fact', args[0]))
                notes.quiet += 1 if args[0] else -1
            elif notes.quiet:
                return
            elif event == 'open':
                path, mode, flags = args
                if not isinstance(path, int) and not (any(c in mode for c in 'wax') if isinstance(mode, str) else flags & (os.O_WRONLY | os.O_CREAT)):
                    notes.note('file', path)
            elif event in ('os.listdir', 'os.scandir') and not isinstance(args[0], int):
                notes.note('folder', args[0] or '.')

        def noted_stat(path, *args, **kwargs):
            if not Notes.current.quiet and not isinstance(path, int):
                Notes.current.note('there', path)
            return stat(path, *args, **kwargs)

        os.stat = noted_stat
        sys.addaudithook(hook)

    def note(self, kind, path):
        path = os.path.abspath(os.fsdecode(path))
        for name, folder in (('rules/', self.rules), ('tools/', TOOLS + '/')):
            if path.startswith(folder):
                if kind == 'file':
                    source = importlib.util.source_from_cache(path) if path.endswith('.pyc') else path
                    self.reads.add(('code', name + source[len(folder):]))
                return
        if path.startswith(self.root):
            self.reads.add((kind, path[len(self.root):]))
        elif not path.startswith(self.ignored) and path + '/' != self.root:
            self.reads.add((kind, path))

    def told(self, name, make):
        self.quiet += 1
        try:
            value = make()
        finally:
            self.quiet -= 1
        return self.table(value, (name,))

    def table(self, value, where):
        named = isinstance(value, dict) and value and all(isinstance(k, str) and not address(k) for k in value)
        if named:
            return {k: self.table(v, where + (k,)) for k, v in value.items()}
        if isinstance(value, tuple):
            return tuple(self.table(v, where + (k,)) for k, v in enumerate(value))
        found = self.tables[where] = Table(value, where, self.ask)
        if isinstance(value, (dict, set, frozenset)):
            return found
        self.ask(where, WHOLE)
        return value

    def ask(self, where, key):
        if not self.first:
            self.late = f'it asks the table `{where[0]}`'
        if self.copy is None or key == WHOLE:
            self.common.add((where, key))
            return
        self.asks[self.copy].add((where, key))
        a = address(key)
        if a and a != self.copy[-10:-2] and a not in self.words_of(self.copy):
            self.common.add((where, key))

    def words_of(self, copy):
        if copy not in self.words:
            self.words[copy] = {w.decode() for w in WORDS.findall(self.start[copy])}
        return self.words[copy]

    def answer(self, where, key):
        found = self.tables.get(where)
        return digest_of(found.answer(key)) if found is not None else b''


class Copies(list):
    notes = None

    def __iter__(self):
        for p in list.__iter__(self):
            if not self.notes.quiet:
                self.notes.copy = p
            yield p


class Tree(step.Tree):
    def __init__(self, root, mine, notes):
        super().__init__(root, mine)
        self.notes = notes
        self.work(mine)

    def work(self, copies):
        self.mine = [self.key(p) for p in copies]
        self.working = set(self.mine)

    def hot(self, root=None):
        found = Copies(self.mine)
        found.notes = self.notes
        return found

    def open(self, p, mode='r', **options):
        k = self.key(p)
        if 'w' not in mode and not self.notes.quiet:
            if k in self.working:
                self.notes.copy = k
            else:
                if k in self.copies_there and not self.notes.first:
                    self.notes.late = f'it reads another copy, {os.path.basename(k)}'
                self.notes.note('file', k)
        return self.quietly(super().open, p, mode, **options)

    def quietly(self, call, *args, **options):
        self.notes.quiet += 1
        try:
            return call(*args, **options)
        finally:
            self.notes.quiet -= 1

    def read(self, p):
        return self.quietly(super().read, p)

    def write(self, p, data):
        return self.quietly(super().write, p, data)

    def every(self, root=None):
        return self.quietly(super().every)


class Worker:
    def __init__(self, root, mine, folder):
        sys.setrecursionlimit(10000)
        self.notes = Notes(root)
        self.tree = Tree(root, mine, self.notes)
        self.own = sorted(self.tree.own)
        self.folder, self.guard, self.attempt = folder, step.Guard(), 0
        self.record = {}
        self.restart()

    def restart(self):
        self.mods, self.hits = {}, {}
        gc.collect()

    def run(self, n, rule, module):
        batch9_tables.shared = os.path.join(self.folder, rule) if not n else os.path.join(self.folder, str(self.attempt), rule)
        batch9_tables.told = self.notes.told
        os.makedirs(os.path.dirname(batch9_tables.shared), exist_ok=True)
        self.notes.first, self.notes.copy = not n, None
        self.notes.quiet -= 1
        try:
            return step._run_rule(self.tree, self.mods, rule, module, self.guard) + (self.tree.left,)
        finally:
            self.notes.quiet += 1

    def loops(self):
        self.tree.work(self.own)
        return step._loops(self.tree, self.guard)

    def begin(self, rules, path, forms):
        self.restart()
        self.attempt += 1
        self.start = {k: self.tree.read(k) for k in self.own}
        self.digests = {k: digest(v) for k, v in self.start.items()}
        self.before = dict(self.tree.now)
        self.notes.begin(self.start)
        self.record = load(path) if forms else {}
        self.forms = {}
        if any(self.record['forms'][i]['asks'] or self.record['forms'][i]['common'] for i in forms):
            self.tree.work([])
            self.run(0, *rules[0][:2])
            step._undo(self.tree)
        found = {}
        for i in forms:
            form = self.record['forms'][i]
            if any(self.notes.answer(*q) != a for q, a in form['common'].items()):
                continue
            right = [self.notes.answer(where, key) == a for where, key, a in form['asks']]
            known = form['copies']
            self.forms[i] = {}
            for k in self.own:
                same = (one for one in known.get((os.path.basename(k), self.digests[k]), ()) if all(right[q] for q in one[0]))
                if one := next(same, None):
                    self.forms[i][k] = one
            there = {digest(self.digests[k] + one[1]) for k, one in self.forms[i].items()}
            found[i] = len(self.forms[i]), {n for n, need in enumerate(form['needs']) if need is True or need and not there.isdisjoint(need)}
        return found, {k: v for k, v in self.digests.items()}

    def take(self, i):
        self.hits = self.forms.get(i, {})
        left = [k for k in self.own if k not in self.hits]
        self.tree.work(left)
        return len(left)

    def rule(self, n, rule, module):
        if self.own and not self.tree.mine:
            self.tree.changed = {}
            return '', {}, '', 0, []
        return self.run(n, rule, module)

    def again(self):
        self.attempt += 1
        self.restart()
        self.tree.now = dict(self.before)
        self.notes.begin(self.start)

    def why(self, n, rule, module, shared):
        tree = self.tree
        changed = [k for k, b in tree.changed.items() if k in tree.own and tree.now[k] != b]

        def alone(copies):
            step._undo(tree)
            tree.work(copies)
            out = self.run(n, rule, module)
            return out[1] == shared and not out[2]

        if batch9_tables.apart(lambda: alone([])):
            return True
        found = []
        for k in sorted(changed, key=lambda k: len(self.start[k]))[:TRIES]:
            if len(found) < WITNESSES and batch9_tables.apart(lambda: alone([k])):
                found.append(os.path.basename(k))
        return found

    def undo(self):
        step._undo(self.tree)

    def shared(self, files):
        self.tree.now.update(files)

    def give(self):
        for k in self.own:
            with open(os.path.join(self.folder, os.path.basename(k)), 'wb') as f:
                f.write(self.tree.read(k))

    def others(self):
        self.tree.others = {k: p for k in self.tree.copies_there if os.path.isfile(p := os.path.join(self.folder, os.path.basename(k)))}

    def close(self, keep):
        now = self.tree.now
        for k, (_, end, change) in self.hits.items():
            now[k] = patched(self.start[k], change)
            if digest(now[k]) != end:
                raise ValueError(f'{os.path.basename(k)} is damaged in {self.folder}')
        used = [(os.path.basename(k), self.digests[k]) for k in self.hits]
        if not keep:
            return used, {}, set(), {}, ''
        self.notes.reads |= {('code', 'tools/' + os.path.relpath(p, TOOLS)) for m in list(sys.modules.values())
                             if (p := getattr(m, '__file__', None) or '').startswith(TOOLS + '/') and p.endswith('.py') and os.path.basename(p) not in OUTER}
        self.notes.reads |= {('code', 'tools/' + name) for name in BASE}
        said = functools.lru_cache(maxsize=None)(lambda q: (*q, self.notes.answer(*q)))
        made = {(os.path.basename(k), self.digests[k]): (sorted(map(said, self.notes.asks[k]), key=repr) if k in self.notes.asks else [], digest(now[k]), patch(self.start[k], now[k]))
                for k in self.tree.mine}
        return used, made, self.notes.reads, {q: self.notes.answer(*q) for q in self.notes.common}, self.notes.late

    def end(self):
        tree = self.tree
        return {k: v for k, v in tree.now.items() if k in tree.own and tree.names_of_copies().by_name(v) != step.disk(k)}


def serve(conn, root, mine, folder):
    worker = Worker(root, mine, folder)
    while True:
        call = conn.recv()
        if call is None:
            return
        try:
            conn.send((True, getattr(worker, call[0])(*call[1:])))
        except Exception:
            conn.send((False, traceback.format_exc()))


class Crew:
    def __init__(self, root, shares, folder):
        self.one = Worker(root, shares[0], folder) if len(shares) == 1 else None
        self.workers = []
        context = multiprocessing.get_context('fork')
        for mine in shares if not self.one else ():
            here, there = context.Pipe()
            process = context.Process(target=serve, args=(there, root, mine, folder), daemon=True)
            process.start()
            there.close()
            self.workers.append((here, process))

    def ask(self, what, *args, only=None):
        if self.one:
            return [getattr(self.one, what)(*args)]
        chosen = self.workers if only is None else [self.workers[only]]
        for conn, _ in chosen:
            conn.send((what, *args))
        found = [conn.recv() for conn, _ in chosen]
        for right, value in found:
            if not right:
                raise RuntimeError(value)
        return [value for _, value in found]

    def leave(self):
        for conn, process in self.workers:
            conn.send(None)
            process.join()


def load(path):
    try:
        with open(path, 'rb') as f:
            check, data = f.read(16), f.read()
    except OSError:
        check, data = b'', b''
    record = pickle.loads(data) if check and digest(data) == check else {}
    return record if record.get('format') == FORMAT else {'format': FORMAT, 'forms': []}


def save(path, record):
    data = pickle.dumps(record, pickle.HIGHEST_PROTOCOL)
    with open(f'{path}.{os.getpid()}', 'wb') as f:
        f.write(digest(data))
        f.write(data)
    os.replace(f'{path}.{os.getpid()}', path)


@functools.lru_cache(maxsize=None)
def asked_env():
    names = set()
    for path in [*sorted(glob.glob(os.path.join(step.RULES, '*.py'))), *(os.path.join(TOOLS, name) for name in BASE)]:
        with open(path, encoding='utf-8') as f:
            names.update(codegen_signature.ENV.findall(f.read()))
    return tuple((name, os.environ[name]) for name in sorted(names - QUIET_ENV) if name in os.environ)


def parts(rules):
    starts = {rule for rule, _, *marks in step.ORDER if STARTS & set(marks)}
    found = []
    for rule in rules:
        if not found or rule[0] in starts:
            found.append([])
        found[-1].append(rule)
    return found


class Step:
    def __init__(self, root, folder, crew, say):
        self.root, self.folder, self.crew, self.say = root, folder, crew, say
        self.now, self.before, self.starts = {}, {}, {}
        self.known, self.failed, self.taken, self.worked = {}, [], 0, 0
        self.stamp = time.time()
        os.makedirs(folder, exist_ok=True)

    def path(self, name):
        for start, base in (('rules/', step.RULES), ('tools/', TOOLS)):
            if name.startswith(start):
                return os.path.join(base, name[len(start):])

    def value(self, kind, name):
        path = os.path.join(self.root, name)
        if kind == 'file' and path in self.before:
            return digest(self.before[path])
        if kind == 'file' and path in self.starts:
            return self.starts[path]
        if (kind, name) not in self.known:
            self.known[kind, name] = self.found(kind, name, path)
        return self.known[kind, name]

    def found(self, kind, name, path):
        if kind == 'code':
            path = self.path(name)
        if kind == 'fact':
            value = source_facts.fact(self.root, name) if name in source_facts.FACTS else ABSENT
            return digest_of(bool(value) if isinstance(value, str) else value)
        if kind == 'folder':
            return digest_of(sorted(n for n in os.listdir(path) if not UNLISTED.match(n))) if os.path.isdir(path) else b''
        if kind == 'there':
            return b'file' if os.path.isfile(path) else b'folder' if os.path.isdir(path) else b''
        if not os.path.isfile(path):
            return b''
        with open(path, 'rb') as f:
            return digest(f.read())

    def key(self, rules):
        image = bool(os.environ.get('RENUT_CODEGEN_BATCH9_IMAGE'))
        return os.path.join(self.folder, digest_of([FORMAT, sys.version, rules, asked_env(), image, os.environ.get('PYTHONHASHSEED')]).hex() + '.part')

    def old(self, path):
        return self.before.get(path) or step.disk(path)

    def part(self, rules, first):
        t0 = time.time()
        self.before = dict(self.now)
        if rules[0][2] and not first:
            self.crew.ask('give')
            self.crew.ask('others')
        path = self.key(rules)
        record = load(path)
        forms = [i for i, form in enumerate(record['forms']) if all(self.value(*name) == d for name, d in form['strict'].items() if not COPY.match(name[1]))]
        found = self.crew.ask('begin', rules, path, forms)
        self.starts = {k: v for _, digests in found for k, v in digests.items()}
        forms = [i for i in forms if all(i in there for there, _ in found) and all(self.value(*name) == d for name, d in record['forms'][i]['strict'].items() if COPY.match(name[1]))]
        best = max(forms, key=lambda i: sum(there[i][0] for there, _ in found), default=None)
        if best is not None and not sum(there[best][0] for there, _ in found):
            best = None
        form = record['forms'][best] if best is not None else None
        sure = set().union(*(there[best][1] for there, _ in found)) if form else set()
        left = sum(self.crew.ask('take', best))
        run = self.go(rules, form, sure, left)
        if isinstance(run, str):
            self.say(f'  {self.name(rules)}: all copies again, {run}')
            self.crew.ask('again')
            self.now, form, best = dict(self.before), None, None
            left = sum(self.crew.ask('take', None))
            run = self.go(rules, None, set(), left)
        kept = self.close(path, record, best, run)
        self.taken += len(self.starts) - left
        self.worked += left
        if form:
            self.say(f'  {self.name(rules)}: {len(self.starts) - left} copies taken, {left} worked on, {time.time() - t0:.1f} s')
        elif kept:
            self.say(f'  {self.name(rules)}: not kept, {kept}')

    def name(self, rules):
        return rules[0][0] + (f' to {rules[-1][0]}' if len(rules) > 1 else '')

    def go(self, rules, form, sure, left):
        trace, needs, broken = [], [], ''
        for n, (rule, module, _) in enumerate(rules):
            t0 = time.time()
            told = {os.path.join(self.root, k): patched(self.old(os.path.join(self.root, k)), form['texts'][d]) for k, d in form['trace'][n].items()} if form else {}
            answers = self.crew.ask('rule', n, rule, module) if left or not form else []
            errors = [a[2] for a in answers if a[2]]
            shared, clash = {}, ''
            for a in answers:
                for k, v in a[1].items():
                    if shared.setdefault(k, v) != v:
                        clash = 'the processes made different texts of ' + os.path.basename(k)
            need = form['needs'][n] if form else None
            if form:
                if any(told.get(k) != v for k, v in shared.items()):
                    return f'{rule} changes a shared file in another way'
                if told.keys() != shared.keys() and n not in sure:
                    return f'nothing shows that {rule} still changes {", ".join(os.path.basename(k) for k in told.keys() - shared.keys())}'
            whole = {**shared, **told}
            back = [name for a in answers for name in a[4]]
            if back and not errors and not clash and not all(step.only_added(self.now.get(k) or step.disk(k), v) for k, v in whole.items()):
                clash = step.TANGLED % ', '.join(sorted(back))
            if errors or clash:
                if form:
                    return f'{rule} fails: {(errors + [clash])[0]}'
                broken = f'{rule} fails'
                self.crew.ask('undo')
                whole = {k: self.now.get(k) or step.disk(k) for k in shared}
                self.failed.append(rule)
            elif shared and (need is None or need is not True and len(need) < WITNESSES):
                who = next((w for w, a in enumerate(answers) if a[1].keys() == shared.keys()), None)
                more = self.crew.ask('why', n, rule, module, shared, only=who)[0] if who is not None else []
                need = more if more is True else list(dict.fromkeys((need or []) + more))
            if whole:
                self.crew.ask('shared', whole)
                self.now.update(whole)
            trace.append(whole)
            needs.append(need)
            if not form:
                self.say('  %-7s %6d places in %4d copies%s  %5.1f s%s%s' % (
                    rule, sum(step.numbers(a[0]) for a in answers), sum(a[3] for a in answers), ' + pch' if whole else '      ', time.time() - t0,
                    '  TAKEN BACK: ' + (errors + [clash])[0] if errors or clash else '', step.given_back([] if errors or clash else back)))
        return trace, needs, broken

    def close(self, path, record, best, run):
        trace, needs, broken = run
        found = self.crew.ask('close', not broken)
        late = next((f[4] for f in found if f[4]), '')
        if broken or late:
            return broken or late + ', and order.txt does not say so'
        form = record['forms'].pop(best) if best is not None else {'strict': {}, 'common': {}, 'trace': [], 'texts': {}, 'asks': [], 'copies': {}, 'used': {}, 'runs': []}
        if best is None:
            for shared in trace:
                form['trace'].append({os.path.relpath(k, self.root): digest(v) for k, v in shared.items()})
                form['texts'].update({digest(v): patch(self.old(k), v) for k, v in shared.items()})
        ends = {name: digest(start + end) for _, made, *_ in found for (name, start), (_, end, _) in made.items()}
        form['needs'] = [[ends.get(one, one) for one in need] if isinstance(need, list) else need for need in needs]
        numbers = {q: k for k, q in enumerate(form['asks'])}
        for used, made, reads, common, _ in found:
            form['strict'].update({name: self.value(*name) for name in reads})
            form['common'].update(common)
            form['used'].update(dict.fromkeys([*used, *made], self.stamp))
            for name, (asks, end, change) in made.items():
                one = array.array('I', [numbers.setdefault(q, len(numbers)) for q in asks]), end, change
                form['copies'][name] = [one, *form['copies'].get(name, ())][:KEEP_ANSWERS]
        form['asks'] = list(numbers)
        form['runs'] = [self.stamp, *form['runs']][:KEEP_RUNS]
        old = [name for name, stamp in form['used'].items() if stamp < form['runs'][-1]]
        for name in old:
            del form['used'][name], form['copies'][name]
        if old:
            left = {q: k for k, q in enumerate(sorted({q for ones in form['copies'].values() for asks, _, _ in ones for q in asks}))}
            form['asks'] = [form['asks'][q] for q in left]
            form['copies'] = {name: [(array.array('I', [left[q] for q in asks]), end, change) for asks, end, change in ones] for name, ones in form['copies'].items()}
        record['forms'] = [form, *record['forms']][:KEEP_FORMS]
        save(path, record)
        return ''


def clean(folder):
    found = sorted(((os.path.getmtime(p), os.path.getsize(p), p) for p in glob.glob(folder + '/*.part*')), reverse=True)
    total = 0
    for stamp, size, path in found:
        total += size
        if time.time() - stamp > KEEP_DAYS * 86400 or total > LIMIT_GB * 2 ** 30:
            os.remove(path)


def available():
    return zstd is not None and bool(os.environ.get('CODEGEN_CACHE')) and os.environ.get('RENUT_CODEGEN_BATCH9_MEMO', '1') != '0' and \
        os.environ.get('PYTHONHASHSEED', '').isdigit()


def run_all(root, rules, jobs, folder, say=print):
    root = os.path.abspath(root)
    gc.set_threshold(100000, 50)
    shares = step.shares(root, jobs)
    with tempfile.TemporaryDirectory(prefix='codegen_batch9_') as temp:
        crew = Crew(root, shares, temp)
        try:
            before = sum(crew.ask('loops'))
            work = Step(root, folder, crew, say)
            for n, one in enumerate(parts(rules)):
                work.part(one, not n)
            if step.Guard().on:
                say("codegen_batch9: the reset guard's loops: %d before, %d now" % (before, sum(crew.ask('loops'))))
            changed = {k: v for part in crew.ask('end') for k, v in part.items()}
        finally:
            batch9_tables.told = batch9_tables.shared = None
        crew.leave()
    changed.update(work.now)
    clean(folder)
    say(f'codegen_batch9: {work.taken} of {work.taken + work.worked} answers taken from {folder}')
    return step.Tree(root).by_name(changed), work.failed

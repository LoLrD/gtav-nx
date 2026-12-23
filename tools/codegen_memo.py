import concurrent.futures
import hashlib
import os
import pickle
import re

import file_pool

try:
    from compression import zstd
except ImportError:
    zstd = None

LINK = re.compile(r'sub_([0-9A-F]{8})')
CALLED = re.compile(r'\b(?:__imp__)?(\w+)\(ctx, base\)')
HEAD = re.compile(r'^DEFINE_REX_FUNC\((?:__imp__)?(\w+)\) \{$')
SEGMENTS = 12
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def folder():
    cache, step = os.environ.get('CODEGEN_CACHE'), os.environ.get('CODEGEN_STEP')
    return os.path.join(cache, 'memo', step) if cache and step else None


def canonical(value):
    if isinstance(value, (set, frozenset)):
        return ('set', sorted(map(canonical, value), key=repr))
    if isinstance(value, dict):
        return ('dict', sorted(((canonical(k), canonical(v)) for k, v in value.items()), key=repr))
    if isinstance(value, (list, tuple)):
        return [canonical(v) for v in value]
    if value is None or isinstance(value, (str, int, float, bool, bytes)):
        return value
    raise TypeError(f'codegen_memo: no canonical form of {type(value).__name__}')


def digest(value):
    return hashlib.sha256(repr(canonical(value)).encode()).hexdigest()[:32]


def frozen(value):
    return tuple(map(frozen, value)) if isinstance(value, (list, tuple)) else value


def packed(text):
    return zstd.compress(text.encode(), level=1) if zstd else text.encode()


def write_packed(texts):
    def put(one):
        with open(one[0], 'wb') as f:
            f.write(zstd.decompress(one[1]) if zstd else one[1])

    with concurrent.futures.ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as threads:
        list(threads.map(put, texts))


class Memo:
    def __init__(self, name, *context):
        where = folder()
        self.path = where and os.path.join(where, f'{name}-{digest(context)}.pickle')
        self.known, self.new, self.used = {}, {}, set()
        self.segments = 0
        if self.path and os.path.isfile(self.path):
            with open(self.path, 'rb') as f:
                while True:
                    try:
                        self.known.update(pickle.load(f))
                    except EOFError:
                        break
                    except (pickle.UnpicklingError, AttributeError, ValueError):
                        self.known, self.segments = {}, SEGMENTS
                        break
                    self.segments += 1

    def map(self, compute, keys, items):
        keys, items = list(keys), list(items)
        if not self.path:
            return compute(items)
        missing = [k for k, key in enumerate(keys) if key not in self.known]
        if missing:
            found = compute([items[k] for k in missing])
            fresh = {keys[k]: result for k, result in zip(missing, found)}
            self.known.update(fresh)
            self.new.update(fresh)
        self.used.update(keys)
        return [self.known[key] for key in keys]

    def save(self):
        if not self.path or not self.new:
            return
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        if not self.segments or self.segments >= SEGMENTS:
            temp = f'{self.path}.{os.getpid()}'
            with open(temp, 'wb') as f:
                pickle.dump({key: self.known[key] for key in self.used}, f, pickle.HIGHEST_PROTOCOL)
            os.replace(temp, self.path)
        else:
            with open(self.path, 'ab') as f:
                f.write(pickle.dumps(self.new, pickle.HIGHEST_PROTOCOL))


def functions_of(path):
    text = open(path, encoding='utf-8').read()
    lines = text.split('\n')
    found = []
    i = 0
    while i < len(lines):
        m = HEAD.match(lines[i])
        if not m:
            i += 1
            continue
        try:
            j = lines.index('}', i + 1)
        except ValueError:
            j = len(lines)
        body = '\n'.join(lines[i + 1:j])
        found.append((m.group(1), hashlib.blake2b(body.encode(), digest_size=16).digest(),
                      tuple(sorted({int(a, 16) for a in LINK.findall(body)})),
                      tuple(sorted({name for name in CALLED.findall(body) if not name.startswith('sub_')}))))
        i = j + 1
    return found


def file_digest(path):
    return hashlib.sha256(open(path, 'rb').read()).digest()


def file_digests(paths):
    with concurrent.futures.ThreadPoolExecutor(min(8, os.cpu_count() or 1)) as threads:
        return list(threads.map(file_digest, paths))


def by_file(name, work, paths, *context, facts=None):
    memo = Memo(name, *context)
    if not memo.path:
        return file_pool.pool_map(work, paths)
    keys = [(os.path.relpath(path, ROOT), one, facts and digest(facts(path))) for path, one in zip(paths, file_digests(paths))]
    found = memo.map(lambda missing: file_pool.pool_map(work, missing), keys, paths)
    memo.save()
    return found


def mentioned_in(path):
    text = open(path, encoding='utf-8').read()
    return frozenset({'sub_' + a for a in LINK.findall(text)} | set(CALLED.findall(text)))


def mentioned(paths):
    if not folder():
        return {}
    return dict(zip(paths, by_file('mentioned', mentioned_in, paths)))


def rewrite(name, work, paths, *context, facts=None):
    memo = Memo(name, *context)
    if not memo.path:
        return file_pool.pool_map(work, paths)
    before = dict(zip(paths, file_digests(paths)))

    def make(path):
        result = work(path)
        with open(path, 'rb') as f:
            data = f.read()
        return result, None if hashlib.sha256(data).digest() == before[path] else packed(data.decode())

    keys = [(os.path.relpath(path, ROOT), before[path], facts(path) if facts else None) for path in paths]
    missing = {path for path, key in zip(paths, keys) if key not in memo.known}
    found = memo.map(lambda items: file_pool.pool_map(make, items), keys, paths)
    memo.save()
    write_packed([(path, text) for path, (_, text) in zip(paths, found) if text is not None and path not in missing])
    return [result for result, _ in found]


class Functions:
    def __init__(self, name, bodies, named, context, touching=()):
        self.memo = Memo(name, *context)
        self.keys = {}
        if not self.memo.path:
            return
        paths = list(dict.fromkeys(path for path, _ in bodies.values()))
        rows = by_file('texts', functions_of, paths)
        touching = [set(part) for part in touching]
        for found in rows:
            for function, body, links, names in found:
                addr = int(function[4:], 16) if re.fullmatch(r'sub_[0-9A-F]{8}', function) else named.get(function)
                if addr is not None:
                    links += tuple(named[name] for name in names if name in named)
                    self.keys[addr] = (body, addr, *(tuple(a for a in links if a in part) for part in touching))

    def map(self, compute, items):
        items = list(items)
        if not self.memo.path:
            return compute(items)
        return self.memo.map(compute, [(self.keys[item[0]], item[1:]) for item in items], items)

    def save(self):
        self.memo.save()


class Watched(dict):
    def __init__(self, asked, tag, data):
        super().__init__(data)
        self.asked, self.tag = asked, tag

    def __getitem__(self, key):
        self.asked.note(self.tag, key)
        return dict.__getitem__(self, key)

    def get(self, key, default=None):
        self.asked.note(self.tag, key)
        return dict.get(self, key, default)

    def __contains__(self, key):
        self.asked.note(self.tag, key)
        return dict.__contains__(self, key)


class Asked:
    def __init__(self):
        self.keys = None
        self.facts, self.digests = {}, {}

    def note(self, tag, key):
        if self.keys is not None:
            self.keys.add((tag, key))

    def watch(self, tag, data, fact=None):
        plain = dict(data)
        self.facts[tag] = fact or plain.get
        return Watched(self, tag, plain)

    def answer(self, tag, key):
        one = (tag, key)
        if one not in self.digests:
            self.digests[one] = hashlib.blake2b(repr(self.facts[tag](key)).encode(), digest_size=8).digest()
        return self.digests[one]

    def during(self, work, *args):
        self.keys = set()
        try:
            result = work(*args)
        finally:
            keys, self.keys = self.keys, None
        groups = {}
        for tag, key in keys:
            groups.setdefault(tag, []).append(key)
        asked = {tag: sorted(found, key=repr) for tag, found in sorted(groups.items())}
        return result, asked, self.answers(asked)

    def answers(self, asked):
        h = hashlib.blake2b(digest_size=16)
        for tag, keys in asked.items():
            for key in keys:
                h.update(self.answer(tag, key))
        return h.digest()

#!/usr/bin/env python3
import argparse
import ast
import hashlib
import json
import os
import re
import sys

import source_facts

ADDRESS = re.compile(rb'(?<![0-9A-Fa-f])8[23][0-9A-Fa-f]{6}(?![0-9A-Fa-f])')
COMMENT = re.compile(rb'/\*|\*/')
SETTINGS = re.compile(rb'BANJO_HOT_SHARD_COUNT|THEFT4_HOT_MERGED_LOADS|non_\w+_as_local_\w+')
CONDITION = re.compile(rb'^\s*#\s*(?:if|ifdef|ifndef|elif|else|endif)\b')
WORD = re.compile(rb'\b[A-Za-z_]\w*\b')
IMPORTED = re.compile(rb'\b__(?:imp__(?!sub_)|save|rest)\w+')
TABLE = re.compile(r'\{ 0x[0-9A-Fa-f]{8}, (\w+) \}')
HOOKED = re.compile(r'\bBANJO_RENUT_HOOK\(\s*sub_[0-9A-F]{8}\s*,\s*([A-Za-z_]\w*)')
ENV = re.compile(r'os\.environ(?:\.get)?\s*[\(\[]\s*[\'"]([A-Za-z0-9_]+)[\'"]')
CODE = ('.cpp', '.cc', '.c', '.h', '.hpp', '.inc', '.m', '.mm')
DATA = ('.txt', '.json', '.toml')
BINARY = ('.a', '.obj', '.o', '.png', '.jpg', '.bin', '_all.inc')
MENTIONED = ('gtav_defaults.toml', 'gtav_switch.toml', 'gtav_switch_defaults.toml')
PATH_ENV = {'CODEGEN_CACHE', 'CODEGEN_CACHE_GB', 'CODEGEN_STEP', 'REXSDK_DIR', 'REXGLUE', 'REXGLUE_DUMP_IMAGE', 'POST_CODEGEN_JOBS', 'TEMP', 'TMPDIR'}
LINES_ONLY = ('app/CMakeLists.txt', *('app/' + name for name in MENTIONED))
SCANNED = ('app/src', 'sdk/src', 'sdk/include')
RULE_FOLDERS = {'codegen_batch9.py': 'batch9'}
READ = ('sdk/include/rex/ppc/diet_ops.h',)
WHOLE = ('app/config', 'app/src/cpu/hot', 'sdk/src/codegen', 'sdk/include/rex/codegen', 'sdk/src/rexglue')


def digest(data):
    return hashlib.blake2b(data, digest_size=16).hexdigest()


def text_digest(path):
    return digest(open(path, 'rb').read().replace(b'\r\n', b'\n'))


def files(root, folder):
    found = []
    for d, dirs, names in os.walk(os.path.join(root, folder)):
        dirs[:] = sorted(n for n in dirs if n != '__pycache__')
        found += [os.path.relpath(os.path.join(d, n), root) for n in sorted(names)]
    return found


def watched(name):
    return name in READ or name.startswith('app/src/cpu/') and name.endswith('.h') or name.startswith(tuple(f + '/' for f in WHOLE))


def rules_of(tools, name):
    folder = RULE_FOLDERS.get(name)
    return [f'{folder}/{one}' for one in sorted(os.listdir(os.path.join(tools, folder))) if one.endswith(('.py', '.txt'))] if folder else []


def scripts(root):
    tools = os.path.join(root, 'tools')
    names = set(os.listdir(tools))
    todo = ['post_codegen.py']
    seen = set()
    while todo:
        name = todo.pop()
        if name in seen or not os.path.isfile(os.path.join(tools, name)):
            continue
        seen.add(name)
        todo += rules_of(tools, name)
        if not name.endswith('.py'):
            continue
        for node in ast.walk(ast.parse(open(os.path.join(tools, name), 'rb').read())):
            if isinstance(node, ast.Import):
                todo += [a.name.split('.')[0] + '.py' for a in node.names]
            elif isinstance(node, ast.ImportFrom) and node.module and not node.level:
                todo.append(node.module.split('.')[0] + '.py')
            elif isinstance(node, ast.Constant) and isinstance(node.value, str) and node.value in names:
                todo.append(node.value)
    return ['tools/' + name for name in sorted(seen)]


def address_lines(rel, data):
    lines = [line for line in data.splitlines() if ADDRESS.search(line) or SETTINGS.search(line)]
    if lines and rel.endswith(CODE):
        lines = [line for line in data.splitlines()
                 if any(form.search(line) for form in (ADDRESS, SETTINGS, COMMENT, CONDITION))]
    return b'\n'.join(lines)


def lines_digest(root, rel):
    path = os.path.join(root, rel)
    lines = address_lines(rel, open(path, 'rb').read()) if os.path.isfile(path) else b''
    return digest(lines) if lines else ''


class Projections:
    def __init__(self, folder, names=()):
        self.names = {name.encode() for name in names}
        self.path = folder and os.path.join(folder, f'sources-{digest(repr((3, sorted(names))).encode())}.json')
        self.known, self.used = {}, {}
        if self.path and os.path.isfile(self.path):
            try:
                self.known = json.load(open(self.path, encoding='utf-8'))
            except ValueError:
                pass

    def of(self, rel, data):
        key = ('code ' if rel.endswith(CODE) else 'text ') + digest(data)
        if key not in self.known:
            lines = address_lines(rel, data)
            words = set(WORD.findall(data)) & self.names if self.names else IMPORTED.findall(data)
            self.known[key] = [digest(lines) if lines else '', digest(repr(sorted(set(words))).encode()) if words else '']
        self.used[key] = self.known[key]
        return self.known[key]

    def save(self):
        if self.path and self.used.keys() != self.known.keys() or self.path and not os.path.isfile(self.path):
            with open(f'{self.path}.{os.getpid()}', 'w', encoding='utf-8') as f:
                json.dump(self.used, f)
            os.replace(f'{self.path}.{os.getpid()}', self.path)


def scanned_files(root):
    return [f for folder in SCANNED for f in files(root, folder) if not f.endswith(BINARY)]


def host_code(root, texts):
    import import_reads
    hooks = b'\n'.join(data for rel, data in sorted(texts.items()) if '/d3d/hooks/' in rel).decode('utf-8', 'replace')
    forms = [re.findall(r'\b(\w+)\s+' + name + r'\s*\(([^)]*)\)\s*\{', hooks) for name in sorted(set(HOOKED.findall(hooks)))]
    reads = [sorted((str(k), None if v is None else [sorted(part) if isinstance(part, frozenset) else part for part in v]
                     if isinstance(v, tuple) else sorted(v)) for k, v in read(root).items())
             for read in (import_reads.import_reads, import_reads.hook_reads)]
    return digest(repr((forms, reads)).encode())


def scanned(root, folder, names):
    texts = {rel: open(os.path.join(root, rel), 'rb').read() for rel in scanned_files(root)}
    projections = Projections(folder, names)
    rows = [(rel, *found) for rel, data in sorted(texts.items()) if any(found := projections.of(rel, data))]
    projections.save()
    return digest(repr((rows, host_code(root, texts))).encode())


def named(path):
    return [name for name in TABLE.findall(open(path, encoding='utf-8').read()) if not name.startswith('sub_')]


def cache_folder():
    folder = os.environ.get('CODEGEN_CACHE')
    if folder:
        os.makedirs(folder, exist_ok=True)
    return folder or None


def parts(root):
    found = {}
    tools = scripts(root)
    for rel in tools:
        found[rel] = 'file ' + text_digest(os.path.join(root, rel))
    whole = [f for folder in WHOLE for f in files(root, folder)]
    whole += [os.path.relpath(p, root) for p in sorted(os.scandir(os.path.join(root, 'app')), key=lambda e: e.name)
              if p.is_file() and p.name.endswith(('.toml', '.txt')) and p.name != 'CMakeLists.txt' and p.name not in MENTIONED]
    whole += [f for f in files(root, 'app/src') if f.endswith(DATA) or watched(f)] + list(READ)
    for rel in whole:
        found[rel] = 'file ' + text_digest(os.path.join(root, rel))
    texts = {rel: open(os.path.join(root, rel), 'rb').read() for rel in scanned_files(root)}
    projections = Projections(cache_folder())
    for rel, data in texts.items():
        lines, imported = projections.of(rel, data)
        if lines and rel not in found:
            found[rel] = 'lines ' + lines
        if imported:
            found[rel + ' imports'] = 'names ' + imported
    projections.save()
    for rel in LINES_ONLY:
        lines = lines_digest(root, rel)
        if lines:
            found[rel] = 'lines ' + lines
    found['host code'] = 'facts ' + host_code(root, texts)
    for name in source_facts.FACTS:
        found['fact ' + name] = f'value {source_facts.value(root, name)}'
    names = set()
    for rel in tools:
        if rel.endswith('.py'):
            names.update(ENV.findall(open(os.path.join(root, rel), encoding='utf-8', errors='ignore').read()))
    for name in sorted(names - PATH_ENV):
        if name in os.environ:
            found['env:' + name] = 'value ' + digest(os.environ[name].encode())
    return found


def signature(root):
    return digest(''.join(f'{k} {v}\n' for k, v in sorted(parts(root).items())).encode())


def codegen_inputs(root):
    text = open(os.path.join(root, 'app', 'generated', 'codegen.d'), encoding='utf-8').read()
    paths = re.split(r'(?<!\\)\s+', text.replace('\\\n', ' ').split(':', 1)[1].strip())
    return [os.path.relpath(p.replace('\\ ', ' '), root) for p in paths if p]


def same_inputs(main, copy):
    for rel in codegen_inputs(main):
        a, b = os.path.join(main, rel), os.path.join(copy, rel)
        if os.path.realpath(a) == os.path.realpath(b):
            continue
        if not os.path.isfile(b) or open(a, 'rb').read() != open(b, 'rb').read():
            return f'{rel} differs'
    a, b = parts(main), parts(copy)
    changed = sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k))
    return f'{len(changed)} post-codegen inputs differ: {", ".join(changed[:8])}' if changed else ''


def main():
    ap = argparse.ArgumentParser(description='Signature of the post-codegen inputs: the steps and the tools they '
                                             'import, their lists and tomls, the hook addresses the sources name, '
                                             'the generator sources and the environment the steps read')
    ap.add_argument('--root', default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    ap.add_argument('--write', help='write the signature to this file when it changed')
    ap.add_argument('--parts', action='store_true', help='print every input with its digest')
    ap.add_argument('--same', nargs=2, metavar=('MAIN', 'COPY'),
                    help='exit 0 when COPY may take the generated tree of MAIN')
    a = ap.parse_args()
    if a.same:
        reason = same_inputs(*map(os.path.abspath, a.same))
        if reason:
            print(reason)
        sys.exit(1 if reason else 0)
    if a.parts:
        for k, v in sorted(parts(a.root).items()):
            print(k, v)
        return
    value = signature(a.root)
    if a.write:
        try:
            old = open(a.write, encoding='utf-8').read().strip()
        except OSError:
            old = None
        if old != value:
            with open(a.write, 'w', encoding='utf-8') as f:
                f.write(value + '\n')
    else:
        print(value)


if __name__ == '__main__':
    main()

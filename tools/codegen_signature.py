#!/usr/bin/env python3
import argparse
import ast
import hashlib
import os
import re
import sys

ADDRESS = re.compile(rb'(?<![0-9A-Fa-f])8[23][0-9A-Fa-f]{6}(?![0-9A-Fa-f])')
COMMENT = re.compile(rb'/\*|\*/')
SHARDS = re.compile(rb'BANJO_HOT_SHARD_COUNT')
ENV = re.compile(r'os\.environ(?:\.get)?\s*[\(\[]\s*[\'"]([A-Za-z0-9_]+)[\'"]')
CODE = ('.cpp', '.cc', '.c', '.h', '.hpp', '.inc', '.m', '.mm')
DATA = ('.txt', '.json', '.toml')
BINARY = ('.a', '.obj', '.o', '.png', '.jpg', '.bin', '_all.inc')
PATH_ENV = {'REXSDK_DIR', 'REXGLUE', 'REXGLUE_DUMP_IMAGE', 'POST_CODEGEN_JOBS', 'TEMP', 'TMPDIR'}
SCANNED = ('app/src', 'sdk/src', 'sdk/include')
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
    lines = [line for line in data.splitlines() if ADDRESS.search(line) or SHARDS.search(line)]
    if lines and rel.endswith(CODE):
        lines = [line for line in data.splitlines() if ADDRESS.search(line) or SHARDS.search(line) or COMMENT.search(line)]
    return b'\n'.join(lines)


def parts(root):
    found = {}
    tools = scripts(root)
    for rel in tools:
        found[rel] = 'file ' + text_digest(os.path.join(root, rel))
    whole = [f for folder in WHOLE for f in files(root, folder)]
    whole += [os.path.relpath(p, root) for p in sorted(os.scandir(os.path.join(root, 'app')), key=lambda e: e.name)
              if p.is_file() and p.name.endswith(('.toml', '.txt')) and p.name != 'CMakeLists.txt']
    whole += [f for f in files(root, 'app/src') if f.endswith(DATA)]
    for rel in whole:
        found[rel] = 'file ' + text_digest(os.path.join(root, rel))
    for rel in [f for folder in SCANNED for f in files(root, folder)] + ['app/CMakeLists.txt']:
        if rel in found or rel.endswith(BINARY):
            continue
        lines = address_lines(rel, open(os.path.join(root, rel), 'rb').read())
        if lines:
            found[rel] = 'lines ' + digest(lines)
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

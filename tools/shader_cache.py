import ast
import hashlib
import os
import re
import shutil

TOOLS = os.path.dirname(os.path.abspath(__file__))
ENV = re.compile(r'os\.environ(?:\.get)?\s*[\(\[]\s*[\'"]([A-Za-z0-9_]+)[\'"]')
ROOT_DIR = os.environ.get('BANJO_SHADER_CACHE', '')


def digest(*parts):
    h = hashlib.blake2b(digest_size=16)
    for part in parts:
        h.update(part if isinstance(part, bytes) else str(part).encode())
        h.update(b'\0')
    return h.hexdigest()


def identity(scripts, binaries=(), settings=()):
    parts = []
    names = set(os.listdir(TOOLS))
    for script in scripts:
        path = os.path.join(TOOLS, script)
        data = open(path, 'rb').read()
        parts += [script, data]
        text = data.decode('utf-8', errors='ignore')
        for node in ast.walk(ast.parse(data)):
            if isinstance(node, ast.Constant) and isinstance(node.value, str) and node.value in names \
                    and not node.value.endswith('.py') and os.path.isfile(os.path.join(TOOLS, node.value)):
                parts += [node.value, open(os.path.join(TOOLS, node.value), 'rb').read()]
        for name in sorted(set(ENV.findall(text))):
            parts += [name, os.environ.get(name, '\0unset')]
    for path in binaries:
        parts += [os.path.basename(path), open(path, 'rb').read()]
    parts += list(settings)
    return digest(*parts)


def folder(stage):
    if not ROOT_DIR:
        return ''
    path = os.path.join(ROOT_DIR, stage)
    os.makedirs(path, exist_ok=True)
    return path


def fetch(stage, key, targets):
    base = folder(stage)
    if not base:
        return False
    sources = {suffix: os.path.join(base, key + suffix) for suffix in targets}
    if not os.path.isfile(os.path.join(base, key + '.done')):
        return False
    for suffix, target in targets.items():
        if os.path.isfile(sources[suffix]):
            shutil.copyfile(sources[suffix], target)
            os.utime(sources[suffix])
        elif os.path.exists(target):
            os.remove(target)
    for suffix in ('.done', '.json'):
        if os.path.isfile(os.path.join(base, key + suffix)):
            os.utime(os.path.join(base, key + suffix))
    return True


def store(stage, key, sources):
    base = folder(stage)
    if not base:
        return
    tag = f'.{os.getpid()}.tmp'
    for suffix, source in sources.items():
        temp = os.path.join(base, key + suffix + tag)
        if isinstance(source, bytes):
            with open(temp, 'wb') as f:
                f.write(source)
        elif os.path.isfile(source):
            shutil.copyfile(source, temp)
        else:
            continue
        os.replace(temp, os.path.join(base, key + suffix))
    with open(os.path.join(base, key + '.done' + tag), 'w') as f:
        f.write('')
    os.replace(os.path.join(base, key + '.done' + tag), os.path.join(base, key + '.done'))

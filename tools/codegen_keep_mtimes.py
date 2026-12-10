#!/usr/bin/env python3
import hashlib
import json
import os
import sys

RECORD = '.content_mtimes.json'
SKIP = {RECORD, 'codegen.build.stamp'}


def digest(path):
    h = hashlib.blake2b(digest_size=16)
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def main():
    root = sys.argv[1]
    record_path = os.path.join(root, RECORD)
    old = json.load(open(record_path)) if os.path.isfile(record_path) else {}
    new = {}
    kept = 0
    for d, dirs, names in os.walk(root):
        dirs.sort()
        for name in sorted(names):
            if name in SKIP:
                continue
            path = os.path.join(d, name)
            rel = os.path.relpath(path, root)
            content = digest(path)
            stat = os.stat(path)
            mtime = stat.st_mtime_ns
            previous = old.get(rel)
            if previous and previous[0] == content and previous[1] != mtime:
                os.utime(path, ns=(stat.st_atime_ns, previous[1]))
                mtime = previous[1]
                kept += 1
            new[rel] = [content, mtime]
    with open(record_path + '.tmp', 'w') as f:
        json.dump(new, f)
    os.replace(record_path + '.tmp', record_path)
    print(f'codegen_keep_mtimes: {kept} unchanged files keep their time, {len(new)} files recorded')


if __name__ == '__main__':
    main()

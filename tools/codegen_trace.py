#!/usr/bin/env python3
import os
import runpy
import sys

WRITING = os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND
CHANGES = ('os.remove', 'os.rename', 'os.link', 'os.symlink', 'os.truncate', 'shutil.rmtree')


def install(trace):
    out = os.open(trace, os.O_WRONLY | os.O_CREAT | os.O_APPEND, 0o644)
    seen = set()
    stat = os.stat
    asked = ''

    def note(kind, path):
        if asked:
            return
        if path is None or isinstance(path, int):
            path = os.getcwd() if path is None else ''
        path = os.fsdecode(path)
        if path and (kind, path) not in seen:
            seen.add((kind, path))
            os.write(out, f'{kind}\t{os.path.abspath(path)}\n'.encode())

    def hook(event, args):
        nonlocal asked
        if event == 'codegen.fact':
            asked = args[0]
            if asked:
                os.write(out, f'f\t{asked}\n'.encode())
        elif event == 'open':
            path, mode, flags = args
            writes = any(c in mode for c in 'wax+') if isinstance(mode, str) else flags & WRITING
            if isinstance(mode, str) and any(c in mode for c in 'a+'):
                note('r', path)
            note('w' if writes else 'r', path)
        elif event in ('os.listdir', 'os.scandir'):
            note('l', args[0])
        elif event in CHANGES:
            for path in args[:2]:
                if isinstance(path, (str, bytes, os.PathLike)):
                    note('w', path)
        elif event in ('subprocess.Popen', 'os.system', 'os.exec', 'os.posix_spawn'):
            note('x', str(args[0]))

    def traced_stat(path, *args, **kwargs):
        if not isinstance(path, int):
            note('s', path)
        return stat(path, *args, **kwargs)

    os.stat = traced_stat
    sys.addaudithook(hook)


def main():
    trace, tool = sys.argv[1:3]
    sys.argv = sys.argv[2:]
    sys.path[0] = os.path.dirname(os.path.abspath(tool))
    install(trace)
    runpy.run_path(tool, run_name='__main__')


if __name__ == '__main__':
    main()

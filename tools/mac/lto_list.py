#!/usr/bin/env python3
import os
import re
import sys

NAMES = re.compile(rb'(ltrans\d+\.o)\0(ltrans\d+\.ltrans\.o)\0')
UNFINISHED = 'unfinished'
CLOCKS_APART = 5


def records(data):
    first = NAMES.search(data)
    head, at = first.start() if first else 0, 0
    while at < len(data):
        names = NAMES.match(data, at + head)
        if not names:
            raise ValueError(f'no record at {at}')
        yield data[at:names.end()], [name.decode() for name in names.groups()]
        at = names.end()


def written(folder, name):
    try:
        found = os.stat(os.path.join(folder, name))
    except FileNotFoundError:
        return 0
    return found.st_mtime if found.st_size else 0


def main():
    folder = sys.argv[1]
    path = os.path.join(folder, 'cachedata')
    if not os.path.isfile(path):
        return
    since = written(folder, UNFINISHED) or float('inf')
    whole, all_of_them = [], 0
    for record, (part, made) in records(open(path, 'rb').read()):
        all_of_them += 1
        asked, done = written(folder, part), written(folder, made)
        if asked and asked <= done < since - CLOCKS_APART:
            whole.append(record)
    if len(whole) == all_of_them:
        return
    with open(path + '.new', 'wb') as out:
        out.write(b''.join(whole))
    os.replace(path + '.new', path)
    print(f'the link cache: {all_of_them - len(whole)} of {all_of_them} parts are not whole, a stopped link left them; dropped')


if __name__ == '__main__':
    main()

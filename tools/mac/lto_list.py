#!/usr/bin/env python3
import os
import re
import sys

NAMES = re.compile(rb'(ltrans\d+\.o)\0(ltrans\d+\.ltrans\.o)\0')


def records(data):
    first = NAMES.search(data)
    head, at = first.start() if first else 0, 0
    while at < len(data):
        names = NAMES.match(data, at + head)
        if not names:
            raise ValueError(f'no record at {at}')
        yield data[at:names.end()], [name.decode() for name in names.groups()]
        at = names.end()


def main():
    folder = sys.argv[1]
    path = os.path.join(folder, 'cachedata')
    if not os.path.isfile(path):
        return
    ready = {entry.name for entry in os.scandir(folder) if entry.stat().st_size}
    found = list(records(open(path, 'rb').read()))
    whole = [record for record, names in found if ready.issuperset(names)]
    if len(whole) == len(found):
        return
    with open(path + '.new', 'wb') as out:
        out.write(b''.join(whole))
    os.replace(path + '.new', path)
    print(f'the link cache: {len(found) - len(whole)} of {len(found)} parts have no file, a stopped link left them; dropped')


if __name__ == '__main__':
    main()

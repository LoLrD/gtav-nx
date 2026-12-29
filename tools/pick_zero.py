#!/usr/bin/env python3
import argparse
import glob
import os
import sys

OLD = 'csel %0, %3, %4, " #cc'
NEW = 'csel %0, %3, %x4, " #cc'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--gen', required=True)
    parser.add_argument('--restore', action='store_true')
    args = parser.parse_args()
    old, new = (NEW, OLD) if args.restore else (OLD, NEW)
    changed = 0
    for path in glob.glob(os.path.join(args.gen, '*_pch.h')):
        with open(path, encoding='utf-8', newline='') as file:
            text = file.read()
        if not args.restore and 'define REX_PICK(' in text and text.count(OLD) + text.count(NEW) != 1:
            sys.exit(f'pick_zero: {path} has another form of REX_PICK')
        if old in text:
            with open(path, 'w', encoding='utf-8', newline='') as file:
                file.write(text.replace(old, new))
            changed += 1
    print(f'pick_zero: {changed} headers')


if __name__ == '__main__':
    main()

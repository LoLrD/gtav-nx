#!/usr/bin/env python3
import argparse
import datetime
import re
import statistics

STAMP = r'^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]'
MARK = re.compile(STAMP + r'.*\[bench\] MARK (\w+)')
HEAD = re.compile(STAMP + r'.*GPU profile: ([\d.]+) ms per frame over (\d+) frames')
ITEM = re.compile(r'^\s+([\d.]+) ms  (.*)$')
GUARD = re.compile(r'hand-over lost|read after all|reads target .* restore was left out|quarantined|UI depth in parts|'
                   r'hand-over \(banjo_deko3d_color_handover\)|left out so far')
STATES = {'off': (), 'four': ('off',), 'alias': ('four',), 'ui': ('four',), 'all': ('off',), 'cut_all': ('cut_off',),
          'city_on': ('city_off',), 'trevor_on': ('trevor_off',)}
GROUPS = {
    'light tiles': re.compile(r'PS (2BEC04EC|8B0BCF23|5F690C52|AD6CF366|6C26E1A7|573D4BDC|5654D726|CDF6F8AF)'),
    'depth restores': re.compile(r'PS (7AFFD9F0|225C8A00|F1490AFF)'),
    'colour resolves': re.compile(r'^resolves'),
    'clears after them': re.compile(r'^resolves \| the clear after'),
    'interface depth': re.compile(r'^UI depth'),
    'anti-aliasing': re.compile(r'^SMAA|PS 040C1B12'),
    'last tile copies': re.compile(r"^the last tile's copies"),
    'half-size depth': re.compile(r'^draws \d+x\d+ depth \| no pixel shader \| VS 3BE44449|^draws 448x252 depth'),
}


def seconds(stamp):
    return datetime.datetime.strptime(stamp, '%Y-%m-%d %H:%M:%S.%f').timestamp()


def read(path):
    marks, blocks, guards, block = [], [], {}, None
    for line in open(path, encoding='utf-8', errors='replace'):
        if m := MARK.match(line):
            marks.append((seconds(m[1]), m[2]))
        if m := HEAD.match(line):
            block = {'at': seconds(m[1]), 'ms': float(m[2]), 'frames': int(m[3]), 'items': []}
            blocks.append(block)
        elif block is not None and (m := ITEM.match(line)):
            block['items'].append((float(m[1]), m[2]))
        else:
            block = None
        if m := GUARD.search(line):
            guards[m[0].split(' reads ')[0]] = line.strip()[:400]
    return marks, blocks, guards


def main():
    ap = argparse.ArgumentParser(description='GPU ms of each state of tools/mac/console/gpu_pairs.txt, strip_pairs.txt, smaa_pairs.txt or last_tile_pairs.txt and what the keys save')
    ap.add_argument('log')
    ap.add_argument('--period', type=float, default=5.0, help='renut_gpu_profile of the run')
    args = ap.parse_args()
    marks, blocks, guards = read(args.log)
    kinds = {}
    for (start, name), (end, _) in zip(marks, marks[1:]):
        inside = [b for b in blocks if start + args.period + 0.3 <= b['at'] <= end]
        if not inside:
            print(f'{name:10} no whole block')
            continue
        frames = sum(b['frames'] for b in inside)
        total = sum(b['ms'] * b['frames'] for b in inside) / frames
        groups = {g: sum(ms * b['frames'] for b in inside for ms, item in b['items'] if rule.search(item)) / frames
                  for g, rule in GROUPS.items()}
        kinds.setdefault(name.rstrip('0123456789'), []).append((total, groups))
        print(f'{name:10} {total:6.2f} ms, {len(inside)} blocks, {frames} frames  ' +
              ', '.join(f'{g} {v:.2f}' for g, v in groups.items()))
    print()
    mean = {k: statistics.mean(t for t, _ in v) for k, v in kinds.items()}
    for name in ('off', 'city_off', 'trevor_off'):
        if len(kinds.get(name, ())) > 1:
            off = [t for t, _ in kinds[name]]
            print(f'{name} against {name}: {max(off) - min(off):.2f} ms apart')
    for state, against in STATES.items():
        for base in against:
            if state in mean and base in mean:
                print(f'{state:7} saves {mean[base] - mean[state]:+.2f} ms against {base}')
    print()
    for line in guards.values():
        print(line)


if __name__ == '__main__':
    main()

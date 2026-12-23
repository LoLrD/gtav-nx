#!/usr/bin/env python3
import argparse
import datetime
import json
import os

import file_pool

TOOLS = os.path.dirname(os.path.abspath(__file__))
NORMS = os.path.join(TOOLS, 'post_codegen_norms.json')
SLOW = 1.5
NOTICED = 10
LINE = '!' * 100
UNNAMED = ('--gen', '--image', '--xex', '--out', '--list', '--hot', '--no-stamp')


def label(args):
    words = [os.path.splitext(os.path.basename(args[0]))[0]]
    words += [a for a in args[1:] if a.startswith('--') and a not in UNNAMED]
    if '--out' in args:
        words.append(os.path.basename(args[args.index('--out') + 1]))
    return ' '.join(words)


def history(root):
    folder = os.environ.get('CODEGEN_CACHE') or os.path.join(root, 'out')
    return os.path.join(folder, 'post_codegen_times.jsonl')


def past(root):
    path = history(root)
    if not os.path.isfile(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [json.loads(line) for line in f][-50:]


def norms():
    if not os.path.isfile(NORMS):
        return {}
    with open(NORMS, encoding='utf-8') as f:
        return json.load(f)


def busy(load):
    return max(1, load / os.cpu_count())


def compare(times, norm, jobs, load):
    ran = [(name, seconds) for name, how, seconds in times if how == 'run']
    scale = max(1, norm.get('jobs', jobs) / jobs) * busy(load)
    usual = {name: seconds * scale for name, seconds in norm.get('steps', {}).items()}
    slow = [(name, seconds, usual[name]) for name, seconds in ran
            if name in usual and seconds > usual[name] * SLOW and seconds - usual[name] > NOTICED]
    new = [(name, seconds) for name, seconds in ran if usual and name not in usual and seconds > NOTICED]
    total, expected = sum(s for _, s in ran), sum(usual.get(name, 0) for name, _ in ran)
    return ran, total, expected, slow, new


def report(root, times):
    jobs = file_pool.jobs()
    load = round(os.getloadavg()[0], 1)
    ran, total, expected, slow, new = compare(times, norms(), jobs, load)
    whole = sum(seconds for _, _, seconds in times)
    before = past(root)
    row = {'date': datetime.datetime.now().isoformat(' ', 'minutes'), 'copy': os.path.basename(root), 'jobs': jobs,
           'load': load, 'seconds': round(whole, 1), 'steps': [[n, h, round(s, 1)] for n, h, s in times]}
    os.makedirs(os.path.dirname(history(root)), exist_ok=True)
    with open(history(root), 'a', encoding='utf-8') as f:
        f.write(json.dumps(row) + '\n')
    last = f', the last one {before[-1]["seconds"] / 60:.1f} min ({before[-1]["copy"]}, {before[-1]["date"]})' if before else ''
    print(f'post_codegen: the steps took {whole / 60:.1f} min{last}')
    if len(ran) > 20 and before:
        full = {n: s for r in reversed(before) if sum(h == 'run' for _, h, _ in r['steps']) > 20 for n, h, s in r['steps'] if h == 'run'}
        grown = sorted(((s - full[n], n, full[n], s) for n, s in ran if n in full and s - full[n] > NOTICED), reverse=True)[:8]
        for _, name, was, now in grown:
            print(f'post_codegen: {name}: {was:.0f} s the last time, {now:.0f} s now')
    if slow or new or (expected and total > expected * SLOW and total - expected > 60):
        print(LINE)
        print(f'post_codegen: SLOWER THAN THE NORM: {total / 60:.1f} min for {len(ran)} steps, the norm is {expected / 60:.1f} min '
              f'(tools/post_codegen_norms.json; {jobs} processes, load {load})')
        for name, seconds, usual in sorted(slow, key=lambda t: t[2] - t[1]):
            print(f'post_codegen:   {name}: {seconds:.0f} s, the norm is {usual:.0f} s')
        for name, seconds in sorted(new, key=lambda t: -t[1]):
            print(f'post_codegen:   {name}: {seconds:.0f} s, a new step without a norm')
        print('post_codegen: did an update of the base take the parallel form of a step back? (git log -- tools/<step>.py)')
        print(LINE, flush=True)


def main():
    root = os.path.dirname(TOOLS)
    ap = argparse.ArgumentParser(description='The times of the post-codegen steps')
    ap.add_argument('--write-norms', action='store_true', help='make the last full run of each step the norm')
    a = ap.parse_args()
    steps, jobs = {}, 0
    for row in past(root):
        for name, how, seconds in row['steps']:
            if how == 'run':
                steps[name], jobs = round(seconds / busy(row['load']), 1), row['jobs']
    if a.write_norms:
        with open(NORMS, 'w', encoding='utf-8') as f:
            json.dump({'jobs': jobs, 'steps': dict(sorted(steps.items()))}, f, indent=1)
            f.write('\n')
    for name, seconds in sorted(steps.items(), key=lambda t: -t[1]):
        print(f'{seconds:7.1f}  {name}')
    print(f'{sum(steps.values()):7.1f}  in all, {jobs} processes')


if __name__ == '__main__':
    main()

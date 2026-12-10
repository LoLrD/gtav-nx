#!/usr/bin/env python3
import argparse
import collections
import datetime
import re

TS = r"\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]"
MARK = re.compile(TS + r".*\[bench\] MARK (\w+)")
TAKE = re.compile(TS + r".*\[drawlog\] take (\d+) from frame (\d+)")
DRAW = re.compile(r"\[drawlog\] frame (\d+) draw (\d+): vs (\w+) ps (\w+) prim (\d+) count (\d+) -> (?:indices|vertices) (\d+) "
                  r"inst (\d+)(?: tess)? target (\d+)x(\d+) fmt (-?\d+) x(\d+) depth (-?\d+) dc (\w+) blend (\w+) mask (\w+) "
                  r"a2c (\d+) .*?colour at (\w+), depth at (\w+),.*?viewport (\S+) (\S+) (\S+) (\S+) .*?"
                  r"mesh (\w+)\+(\d+) bv (-?\d+) world (\w+)(?: vsc (\w+) psc (\w+))?")
RESOLVE = re.compile(r"\[drawlog\] frame (\d+) resolve (colour|depth) at (\w+) \((\d+)x(\d+)\) -> texture (\w+), flags (\w+)")
CLEAR = re.compile(r"\[drawlog\] frame (\d+) clear flags (\w+) .*?colour at (\w+) (\d+)x(\d+), depth at (\w+)")
SAMPLE = re.compile(r"\[drawlog\] frame (\d+) sample slot (\d+) texture (\w+)")


def ts(s):
    return datetime.datetime.strptime(s, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def load_fx(path):
    fx = {}
    if path:
        for line in open(path):
            h, kind, name = line.rstrip('\n').split('\t')
            fx[(kind, h)] = name
    return fx


def category(d, fx):
    w, h, colors, depth_fmt = d['w'], d['h'], d['colors'], d['depth']
    ps = fx.get(('ps', d['ps']), '?') if d['ps'] != '0000000000000000' else '-'
    vs = fx.get(('vs', d['vs']), '?')
    name = ps if ps not in ('-', '?') else vs
    if d['color_va'] == '00000000' and depth_fmt >= 0:
        if d['vh'] == 640 and d['vw'] == 640:
            return 'cascades', name
        return 'depth-only', name
    if (w, h) == (128, 128):
        return 'reflection map', name
    if name.startswith('ptfx') or name.startswith('ptxgpu'):
        return 'particles', name
    if name.startswith('water') or name.startswith('river'):
        return 'water', name
    if colors >= 3:
        return 'gbuffer', name
    if name.startswith('postfx') or name.startswith('dof') or name.startswith('bloom'):
        return 'postfx', name
    if name.startswith('deferred_lighting') or name.startswith('tiled_lighting') or name.startswith('lights'):
        return 'lighting', name
    if name.startswith('cascadeshadows'):
        return 'shadow receive', name
    if name.startswith('sky') or name.startswith('clouds'):
        return 'sky', name
    if w * h < 768 * 432 // 4 and (w, h) not in ((512, 256), (512, 512)):
        return 'small %dx%d' % (w, h), name
    return 'other %dx%d' % (w, h), name


def main():
    a = argparse.ArgumentParser()
    a.add_argument('log')
    a.add_argument('--fx')
    a.add_argument('--passes', action='store_true')
    a.add_argument('--effects', type=int, default=0)
    args = a.parse_args()
    fx = load_fx(args.fx)
    marks = {}
    takes = {}
    frames = collections.defaultdict(lambda: {'draws': [], 'resolves': [], 'clears': [], 'samples': []})
    pending = []
    segment = collections.Counter()
    for line in open(args.log, errors='replace'):
        if '[drawlog]' not in line and '[bench] MARK' not in line:
            continue
        m = MARK.search(line)
        if m:
            marks[m.group(2)] = ts(m.group(1))
            continue
        m = TAKE.search(line)
        if m:
            takes[int(m.group(2))] = (ts(m.group(1)), int(m.group(3)))
            continue
        m = SAMPLE.search(line)
        if m:
            pending.append((int(m.group(1)), m.group(3)))
            continue
        m = DRAW.search(line)
        if m:
            g = m.groups()
            f = int(g[0])
            d = dict(vs=g[2], ps=g[3], prim=int(g[4]), count=int(g[6]), inst=int(g[7]), w=int(g[8]), h=int(g[9]),
                     fmt=int(g[10]), colors=int(g[11]), depth=int(g[12]), dc=g[13], blend=g[14], mask=g[15],
                     color_va=g[17], depth_va=g[18], vy=float(g[20]), vw=float(g[21]), vh=float(g[22]), mesh=g[23], start=int(g[24]),
                     bv=int(g[25]), world=g[26], vsc=g[27] or g[26], psc=g[28] or '',
                     samples=[t for (ff, t) in pending if ff == f])
            pending = []
            d['cat'], d['fx'] = category(d, fx)
            d['seg'] = segment[f]
            frames[f]['draws'].append(d)
            continue
        m = RESOLVE.search(line)
        if m:
            g = m.groups()
            segment[int(g[0])] += 1
            frames[int(g[0])]['resolves'].append(dict(kind=g[1], src=g[2], w=int(g[3]), h=int(g[4]), tex=g[5],
                                                      flags=g[6], at=len(frames[int(g[0])]['draws'])))
            continue
        m = CLEAR.search(line)
        if m:
            g = m.groups()
            segment[int(g[0])] += 1
            frames[int(g[0])]['clears'].append(dict(flags=g[1], color=g[2], w=int(g[3]), h=int(g[4]), depth=g[5]))
    scenes = [k for k in marks if not k.endswith('_end')]

    def scene_of(t):
        for k in scenes:
            if marks[k] - 1 <= t <= marks.get(k + '_end', 1e18) + 1:
                return k
        return None

    by_scene = collections.OrderedDict((k, []) for k in scenes)
    for take, (t, first) in sorted(takes.items()):
        sc = scene_of(t)
        if sc is None:
            continue
        for f in (first, first + 1):
            if frames[f]['draws']:
                by_scene[sc].append((take, f))

    order = ['cascades', 'reflection map', 'gbuffer', 'lighting', 'shadow receive', 'water', 'particles', 'sky',
             'postfx']
    print('draws a frame by pass (mean over the frames taken)')
    rows = collections.OrderedDict()
    for sc, fl in by_scene.items():
        if not fl:
            continue
        c = collections.Counter()
        for _, f in fl:
            for d in frames[f]['draws']:
                c[d['cat']] += 1
        n = len(fl)
        rows[sc] = (n, {k: v / n for k, v in c.items()}, sum(len(frames[f]['draws']) for _, f in fl) / n)
    cats = order + sorted({k for _, cc, _ in rows.values() for k in cc} - set(order))
    print('%-22s' % 'pass' + ''.join('%10s' % sc for sc in rows))
    for k in cats:
        print('%-22s' % k + ''.join('%10.0f' % rows[sc][1].get(k, 0) for sc in rows))
    print('%-22s' % 'all' + ''.join('%10.0f' % rows[sc][2] for sc in rows))
    print('%-22s' % 'frames' + ''.join('%10d' % rows[sc][0] for sc in rows))

    print('\ncascades: draws by cascade, instances in several cascades, repeats within a cascade')
    for sc, fl in by_scene.items():
        per = collections.Counter()
        spread = collections.Counter()
        repeats = 0
        same_mesh_other_world = 0
        n = len(fl)
        for _, f in fl:
            seen = collections.defaultdict(set)
            within = collections.Counter()
            for d in frames[f]['draws']:
                if d['cat'] != 'cascades':
                    continue
                cas = int(d['vy'] // 640) if d['vh'] > 0 else -1
                per[cas] += 1
                key = (d['mesh'], d['start'], d['count'], d['bv'], d['world'])
                seen[key].add(cas)
                within[(cas, d['vs'], d['ps']) + key] += 1
            for key, cs in seen.items():
                spread[len(cs)] += 1
            repeats += sum(v - 1 for v in within.values() if v > 1)
        if not n:
            continue
        print('  %-6s by cascade %s; instances in 1/2/3/4 cascades %s; exact repeats in a cascade %.1f a frame' % (
            sc, ' '.join('%d:%.0f' % (k, v / n) for k, v in sorted(per.items())),
            '/'.join('%.0f' % (spread[i] / n) for i in (1, 2, 3, 4)), repeats / n))

    print('\nexact repeats (same shaders, mesh, range, world, target, viewport) by pass, a frame')
    for sc, fl in by_scene.items():
        rep = collections.Counter()
        for _, f in fl:
            c = collections.Counter()
            for d in frames[f]['draws']:
                c[(d['cat'], d['seg'], d['color_va'], d['depth_va'], d['vy'], d['vs'], d['ps'], d['mesh'], d['start'],
                   d['count'], d['bv'], d['vsc'], d['psc'], d['blend'], tuple(d['samples']))] += 1
            for k, v in c.items():
                if v > 1 and k[7] != '00000000':
                    rep[k[0]] += v - 1
        n = len(fl)
        if n:
            print('  %-6s %s' % (sc, ', '.join('%s %.1f' % (k, v / n) for k, v in rep.most_common())))

    print('\nruns of unindexed draws with the same state, constants and textures as the draw before (mergeable), a frame')
    for sc, fl in by_scene.items():
        merge = collections.Counter()
        total = collections.Counter()
        for _, f in fl:
            prev = None
            for d in frames[f]['draws']:
                key = (d['vs'], d['ps'], d['prim'], d['dc'], d['blend'], d['mask'], d['color_va'], d['depth_va'], d['vy'],
                       d['vsc'], d['psc'], tuple(d['samples']))
                if d['mesh'] == '00000000':
                    total[d['cat']] += 1
                    if key == prev:
                        merge[d['cat']] += 1
                prev = key if d['mesh'] == '00000000' else None
        n = len(fl)
        if n:
            print('  %-6s %s' % (sc, ', '.join('%s %.0f of %.0f' % (k, merge[k] / n, v / n) for k, v in total.most_common(6))))

    print('\nresolves a frame: count by kind, and whether a later draw (this frame or the next) samples the texture')
    for sc, fl in by_scene.items():
        stats = collections.Counter()
        unread = collections.Counter()
        n = 0
        for take, f in fl:
            if not frames[f + 1]['draws'] and (take, f - 1) in fl:
                continue
            n += 1
            later = [t for d in frames[f]['draws'] for t in d['samples']]
            nxt = [t for d in frames[f + 1]['draws'] for t in d['samples']]
            for r in frames[f]['resolves']:
                stats[r['kind']] += 1
                after = [t for d in frames[f]['draws'][r['at']:] for t in d['samples']]
                if r['tex'] not in after and r['tex'] not in nxt:
                    unread['%s %dx%d' % (r['kind'], r['w'], r['h'])] += 1
        if n:
            print('  %-6s %s; never sampled: %s' % (sc, ', '.join('%s %.1f' % (k, v / n) for k, v in stats.items()),
                                                  ', '.join('%s %.1f' % (k, v / n) for k, v in unread.most_common(8))))

    if args.effects:
        print('\ntop effects by pass, draws a frame')
        for sc, fl in by_scene.items():
            n = len(fl)
            if not n:
                continue
            c = collections.Counter()
            for _, f in fl:
                for d in frames[f]['draws']:
                    c[(d['cat'], d['fx'])] += 1
            print('  ' + sc)
            for (cat, name), v in c.most_common(args.effects):
                print('    %-18s %-40s %6.1f' % (cat, name, v / n))

    if args.passes:
        for sc, fl in by_scene.items():
            if not fl:
                continue
            take, f = fl[0]
            print('\n%s: frame %d (take %d), passes in order' % (sc, f, take))
            prev = None
            run = []

            def flush():
                if run:
                    d0 = run[0]
                    c = collections.Counter(d['fx'] for d in run)
                    print('  %-16s %4d  %dx%d x%d c=%s d=%s  %s' % (d0['cat'], len(run), d0['w'], d0['h'], d0['colors'],
                                                                 d0['color_va'], d0['depth_va'],
                                                                 ' '.join('%s:%d' % kv for kv in c.most_common(4))))
            for d in frames[f]['draws']:
                key = (d['color_va'], d['depth_va'], d['cat'])
                if key != prev:
                    flush()
                    run = []
                    prev = key
                run.append(d)
            flush()


if __name__ == '__main__':
    main()

import argparse
import datetime
import math
import os
import re
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench_threads as bt

ap = argparse.ArgumentParser()
ap.add_argument("run")
ap.add_argument("--base", default="off", help="the set the others are compared with")
ap.add_argument("--skip", type=float, default=1.5, help="seconds left out after a switch")
ap.add_argument("--block", type=float, default=5.0, help="seconds of a block of counted frames")
a = ap.parse_args()

STAMP = re.compile(r"^\[(\S+ \S+)\]")
MARK = re.compile(r"\[bench\] MARK (\w+)$")
WORDS = re.compile(r"\[controls\] words 83DDDBE8: \S+ (\S+)")
REPORT = re.compile(r"frame pacing \(blur-nx, for 1 % lows\), ([\d.]+) s: (\d+) game frames")
LIMITS = re.compile(r"game thread's waits for the renderer per second .*?the display's refresh \d+ \(([\d.]+) ms\), the frame limiter "
                    r"\d+ \(([\d.]+) ms\), the game's own limiter \d+ \(([\d.]+) ms\)")
BINS = re.compile(r"frame pacing's bins \(a quarter ms each, bin:count\): game ((?:\d+:\d+ ?)+)")
WIN = re.compile(r"^==== ([\d.]+) s .*?game ([\d.]+) fps")
THREAD = re.compile(r'^-- thread \d+ "([^"]*)": CPU ([\d.]+)%')
GROUPS = (("Main XThread", "main on a core"), ("XT@837C5368", "sound engine"), ("XT@8321B728", "workers, game's draw"),
          ("renut render", "renut render"))
AUDIO = re.compile(r"(\d+) requests without data, (\d+) silent gaps.*?(\d+) wakes with every buffer released")
FAILED = re.compile(r"\[controls\] set (\S+) (\S+): false")


def stamp(text):
    return datetime.datetime.strptime(text, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def inverse(square):
    n = len(square)
    table = [row[:] + [float(i == j) for j in range(n)] for i, row in enumerate(square)]
    for i in range(n):
        p = max(range(i, n), key=lambda k: abs(table[k][i]))
        table[i], table[p] = table[p], table[i]
        table[i] = [v / table[i][i] for v in table[i]]
        for k in range(n):
            if k != i:
                table[k] = [u - table[k][i] * v for u, v in zip(table[k], table[i])]
    return [row[n:] for row in table]


def effects(points):
    points = sorted(points)
    first = points[0][0]
    rows = [[1.0, (t - first) / 100] + [shares.get(k, 0.0) for k in kinds] for t, shares, _ in points]
    values = [p[2] for p in points]
    n = len(rows[0])
    if len(rows) <= n + 1:
        return None
    inv = inverse([[sum(r[i] * r[j] for r in rows) for j in range(n)] for i in range(n)])
    right = [sum(r[i] * v for r, v in zip(rows, values)) for i in range(n)]
    c = [sum(inv[i][j] * right[j] for j in range(n)) for i in range(n)]
    rest = [v - sum(x * y for x, y in zip(r, c)) for r, v in zip(rows, values)]
    square = statistics.mean(v * v for v in rest)
    link = max(0.0, statistics.mean(x * y for x, y in zip(rest, rest[1:])) / square)
    scale = sum(v * v for v in rest) / (len(rows) - n) * (1 + 2 * link)
    return {k: (c[i + 2], math.sqrt(scale * inv[i + 2][i + 2])) for i, k in enumerate(kinds)}


marks, frames, reports, limits, bins, failed, t = {}, [], [], [], [], set(), None
for line in open(os.path.join(a.run, "renut.log"), errors="replace"):
    m = STAMP.match(line)
    if m:
        t = stamp(m.group(1))
    if m := MARK.search(line.rstrip()):
        marks[m.group(1)] = t
    elif m := WORDS.search(line):
        frames.append((t, int(m.group(1), 16)))
    elif m := REPORT.search(line):
        reports.append((t, float(m.group(1)), int(m.group(2))))
    elif m := LIMITS.search(line):
        limits.append((t, sum(float(v) for v in m.groups())))
    elif m := BINS.search(line):
        bins.append((t, [(int(b) / 4, int(n)) for b, n in re.findall(r"(\d+):(\d+)", m.group(1))]))
    elif m := FAILED.search(line):
        failed.add(f"{m.group(1)} {m.group(2)}")
windows = sorted((marks[n], marks[n + "_end"], n, n.split("_", 1)[1]) for n in marks if n + "_end" in marks)
kinds = sorted({w[3] for w in windows} - {a.base})


def shares(start, end):
    covered = {}
    for lo, hi, _, kind in windows:
        part = max(0.0, min(end, hi) - max(start, lo))
        if part:
            covered[kind] = covered.get(kind, 0.0) + part
    total = sum(covered.values())
    return {k: v / total for k, v in covered.items()} if total > 0.9 * (end - start) else None


blocks = []
for lo, hi, name, kind in windows:
    inside = [f for f in frames if lo + a.skip <= f[0] <= hi + 0.1]
    if len(inside) > 1:
        print(f"{name:<12} {(inside[-1][0] - inside[0][0]) * 1000 / (inside[-1][1] - inside[0][1]):6.2f} ms a frame, "
              f"{inside[-1][1] - inside[0][1]} frames in {inside[-1][0] - inside[0][0]:.1f} s")
        first = inside[0]
        for f in inside[1:]:
            if f[0] - first[0] >= a.block - 0.6:
                blocks.append(((f[0] + first[0]) / 2, {kind: 1.0}, (f[0] - first[0]) * 1000 / (f[1] - first[1])))
                first = f

table = {"frame, counted": blocks, "frame, 10 s reports": [], "frame without the limiter": []}
for end, length, count in reports:
    if part := shares(end - length, end):
        table["frame, 10 s reports"].append((end - length / 2, part, 1000 * length / count))
        wait = min(limits, key=lambda x: abs(x[0] - end), default=None)
        if wait and abs(wait[0] - end) < 2:
            table["frame without the limiter"].append((end - length / 2, part, (1000 - wait[1]) * length / count))

profile, at, audio = [], 0.0, [0, 0, 0]
path = os.path.join(a.run, "rex_profile.log")
for line in open(path, errors="replace") if os.path.isfile(path) else []:
    if m := WIN.match(line):
        at += float(m.group(1))
        profile.append({"end": at, "len": float(m.group(1)), "fps": float(m.group(2)), "cpu": {}, "audio": (0, 0, 0)})
    elif profile and (m := THREAD.match(line)):
        group = next((g for start, g in GROUPS if m.group(1).startswith(start)), "other threads")
        for g in (group, "all threads"):
            profile[-1]["cpu"][g] = profile[-1]["cpu"].get(g, 0.0) + float(m.group(2))
    elif profile and (m := AUDIO.search(line)):
        profile[-1]["audio"] = tuple(int(v) for v in m.groups())
if len(profile) > 6 and len(reports) > 6:
    offset, _ = bt.align(profile, [(r[0], r[2] / r[1]) for r in reports])
    for p in profile:
        end = p["end"] + offset
        if part := shares(end - p["len"], end):
            cpu = {g: v * 10 / p["fps"] for g, v in p["cpu"].items()}
            cpu["main off a core"] = 1000 / p["fps"] - cpu.get("main on a core", 0.0)
            for g in ["main off a core"] + [g for _, g in GROUPS] + ["other threads", "all threads"]:
                table.setdefault(g, []).append((end - p["len"] / 2, part, cpu.get(g, 0.0)))
            audio = [x + y for x, y in zip(audio, p["audio"])]

alone = {name: [v for _, part, v in points if part.get(a.base, 0) > 0.8] for name, points in table.items()}
print(f"== {a.base} by itself, ms a frame: " + ", ".join(f"{name} {statistics.mean(v):.1f}" for name, v in alone.items() if v))
print(f"== against {a.base}, ms a frame (one standard error)")
print(" " * 28 + "".join(f"{k:>18}" for k in kinds))
for name, points in table.items():
    if found := effects(points) if points else None:
        print(f"   {name:<25}" + "".join(f"{found[k][0]:>+9.2f} ± {found[k][1]:4.2f} " + ("*" if abs(found[k][0]) > 2 * found[k][1] else " ")
                                         for k in kinds) + f"  {len(points)} points")
print("   *: more than two errors")
for kind in [a.base] + kinds:
    total = {}
    for end, h in bins:
        part = shares(end - 10, end)
        if part and part.get(kind, 0) > 0.8:
            for ms, n in h:
                total[ms] = total.get(ms, 0) + n
    count, seen = sum(total.values()), 0
    for ms in sorted(total):
        seen += total[ms]
        if seen >= 0.99 * count:
            print(f"   {kind}: p99 {ms:.1f} ms, over 40 ms {100 * sum(n for v, n in total.items() if v >= 40) / count:.1f} %, "
                  f"over 45 ms {100 * sum(n for v, n in total.items() if v >= 45) / count:.1f} %, "
                  f"at the limiter (33.0-33.75 ms) {100 * sum(n for v, n in total.items() if 33 <= v <= 33.5) / count:.0f} % of {count} frames")
            break
print(f"   sound: {audio[0]} requests without data, {audio[1]} silent gaps, {audio[2]} wakes with every buffer released")
if failed:
    print("   NOT SET:", ", ".join(sorted(failed)))

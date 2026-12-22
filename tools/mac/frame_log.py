import argparse
import os
import re
import statistics

ap = argparse.ArgumentParser()
ap.add_argument("run", help="a console run with rex_frames.log")
ap.add_argument("--top", type=int, default=3, help="slowest seconds to show")
ap.add_argument("--calm", type=float, default=36.0, help="frames up to this many ms are the ones to compare with")
ap.add_argument("--least", type=float, default=0.3, help="leave out the rows that change by less, ms")
a = ap.parse_args()

rows, names = [], []
for line in open(os.path.join(a.run, "rex_frames.log"), errors="replace"):
    if line.startswith("columns "):
        head, tail = line.split(" free0 ", 1)
        threads = re.findall(r'"([^"]*)"', head)
        taken = re.findall(r'"([^"]*)"', tail.split("taken:")[1].split(" system unknown")[0])
        names = (["thread " + t for t in threads] + [f"core {k} without our threads" for k in range(3)] + ["core 3: idle and system"]
                 + ["took main's core: " + t for t in taken + ["system", "unknown"]] + ["sounds", "xma contexts", "xma us", "bodies"])
    elif names and re.match(r"^[\d.]+ [\d.]+ ", line):
        values = [float(v) for v in line.replace("|", " ").split()]
        if len(values) == len(names) + 2:
            rows.append((values[0], values[1], dict(zip(names, values[2:]))))
rows = sorted({r[0]: r for r in rows}.values(), key=lambda r: r[0])
if not rows:
    raise SystemExit("no frames in rex_frames.log")


def mean(part):
    keys = {k for r in part for k in r[2]}
    return {k: statistics.mean(r[2].get(k, 0.0) for r in part) for k in keys}


calm = [r for r in rows if r[1] <= a.calm]
base = mean(calm) if calm else {}
print(f"{len(rows)} frames, {len(calm)} of them up to {a.calm:.0f} ms: mean {statistics.mean(r[1] for r in calm) if calm else 0:.1f} ms")
left = rows
for place in range(a.top):
    best = None
    for i, r in enumerate(left):
        part = [q for q in left[max(0, i - 60):i + 1] if r[0] - q[0] < 1000]
        if part[-1][0] - part[0][0] > 800 and (best is None or statistics.mean(q[1] for q in part) > best[0]):
            best = (statistics.mean(q[1] for q in part), part)
    if best is None:
        break
    length, part = best
    now = mean(part)
    print(f"\n== slow second {place + 1}: {len(part)} frames of {length:.1f} ms, {(part[-1][0] - rows[0][0]) / 1000:.1f} s after the first frame in the log")
    print(f"   {'':<44}{'here':>8}{'calm':>8}{'more':>8}")
    for k in sorted(now, key=lambda k: -abs(now[k] - base.get(k, 0.0)) / (1000 if k == "xma us" else 1)):
        more = now[k] - base.get(k, 0.0)
        if abs(more) >= a.least * (1000 if k == "xma us" else 1):
            print(f"   {k:<44}{now[k]:8.2f}{base.get(k, 0.0):8.2f}{more:+8.2f}")
    left = [r for r in left if abs(r[0] - part[len(part) // 2][0]) > 1500]

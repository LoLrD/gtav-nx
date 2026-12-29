import argparse
import datetime
import math
import os
import re
import statistics

import goals

ap = argparse.ArgumentParser()
ap.add_argument("run")
ap.add_argument("--base", default="now", help="the way the others are compared with")
ap.add_argument("--block", type=int, help="turns in one there and back; two of each way by default")
a = ap.parse_args()

STAMP = re.compile(r"^\[(\S+ \S+)\]")
WORDS = re.compile(r"\[controls\] words 83DDDBE8: \S+ (\S+)")
SET = re.compile(r"\[controls\] set (\S+) (\S+): (\w+)")
AUDIO = re.compile(r"(\d+) requests without data, (\d+) silent gaps")

t, way, counts, turns, refused = None, None, [], [], []


def close():
    if way and len(counts) > 1 and counts[-1][1] > counts[0][1]:
        turns.append((way, 1000 * (counts[-1][0] - counts[0][0]) / (counts[-1][1] - counts[0][1])))
    elif way:
        turns.append((way, None))


for line in open(os.path.join(a.run, "renut.log"), errors="replace"):
    if m := STAMP.match(line):
        t = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
    if "Loaded config" in line:
        way, counts, turns, refused = None, [], [], []
    if m := re.search(r"\[bench\] MARK (way_(\w+)|turns_end)", line):
        close()
        way, counts = m.group(2), []
    if way and (m := SET.search(line)) and m.group(3) != "true":
        refused.append(m.group(1))
    if way and (m := WORDS.search(line)):
        counts.append((t, int(m.group(1), 16)))

size = a.block or 2 * len({w for w, _ in turns})
blocks = [turns[i:i + size] for i in range(0, len(turns) - size + 1, size)] if turns else []
blocks = [b for b in blocks if all(ms for _, ms in b)]
ways = [w for w in dict.fromkeys(w for w, _ in turns) if w != a.base]
if len(blocks) < 3:
    raise SystemExit(f"only {len(turns)} turns with counted frames: not a finished run of a script with way_ marks")


def ms_of(block, name):
    return statistics.mean(ms for w, ms in block if w == name)


base = [ms_of(b, a.base) for b in blocks]
print(f"{a.base}: {statistics.mean(base):.2f} ms a frame, {len(blocks)} blocks of {size} turns")
for name in ways:
    change = [ms_of(b, name) - x for b, x in zip(blocks, base)]
    mean, error = statistics.mean(change), statistics.stdev(change) / math.sqrt(len(change))
    print(f"{name}: {mean:+.2f} ± {error:.2f} ms a frame, {abs(mean) / error:.1f} errors, shorter in {sum(c < 0 for c in change)} blocks of {len(change)}")
whole = goals.read(goals.last_run(os.path.join(a.run, "renut.log")))
first = min((at for name, at in whole["marks"].items() if name.startswith("way_")), default=0.0)
print("\n".join(goals.goals(whole, first, whole["marks"].get("turns_end", 1e12))))
path = os.path.join(a.run, "rex_profile.log")
if os.path.isfile(path):
    sound = [tuple(map(int, m)) for m in AUDIO.findall(open(path, errors="replace").read())]
    print(f"sound, by the profiler's reports: requests without data {' '.join(str(s[0]) for s in sound)}; silent gaps {' '.join(str(s[1]) for s in sound)}")
if refused:
    print(f"NOT SET {len(refused)} times: {', '.join(sorted(set(refused)))}")

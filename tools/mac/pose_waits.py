import argparse
import datetime
import os
import re

import goals

ap = argparse.ArgumentParser()
ap.add_argument("log", help="a run's folder with renut.log, or a log")
ap.add_argument("--from-s", type=float, default=0, help="seconds after MARK chain")
ap.add_argument("--to-s", type=float, default=1e9)
a = ap.parse_args()

STAMP = re.compile(r"^\[(\S+ \S+)\]")
LINE = re.compile(r"\[pose-waits\] (\d+) frames, (all|over 40 ms): waited ([\d.]+) ms a frame for ([\d.]+) poses \(stood ([\d.]+)\), the last one started "
                  r"([\d.]+) after the wait began and ran ([\d.-]+); waiting for each at its first read saves ([\d.]+), for all after "
                  r"the update list ([\d.]+); 1 ms or more in (\d+) %; not read ([\d.]+); still waited, by the first reader:(.*)")
PERSON = re.compile(r"\[pose-waits\] (\d+) frames, (all|over 40 ms): waited ([\d.]+) ms a frame in ([\d.]+) waits for the next person, "
                    r"([\d.]+) of it with a pose not started; a pose runs ([\d.]+), the main thread doing one itself there saves ([\d.-]+)")
PLACE = re.compile(r" (.+?) ([\d.]+) reads ([\d.]+) ms;")

path = os.path.join(a.log, "renut.log") if os.path.isdir(a.log) else a.log
t, start, rows, people = None, None, [], []
for line in open(path, errors="replace"):
    if m := STAMP.match(line):
        t = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
    if "Loaded config" in line:
        start, rows, people = None, [], []
    if line.rstrip().endswith("MARK chain"):
        start = t
    if m := LINE.search(line):
        rows.append((t - start if start else 0.0, m))
    if m := PERSON.search(line):
        people.append((t - start if start else 0.0, m))
rows, people = ([(s, m) for s, m in lines if (start is None or s > 0) and a.from_s <= s <= a.to_s] for lines in (rows, people))
if not rows:
    raise SystemExit("no [pose-waits] lines there")
for kind in ("all", "over 40 ms"):
    lines = [(s, m) for s, m in rows if m.group(2) == kind]
    frames = sum(int(m.group(1)) for _, m in lines)
    if not frames:
        continue
    mean = [sum(int(m.group(1)) * float(m.group(k)) for _, m in lines) / frames for k in range(3, 12)]
    print(f"frames {kind}: {frames}; waited {mean[0]:.2f} ms for {mean[1]:.1f} poses (stood {mean[2]:.2f}), the last one started {mean[3]:.2f} later and ran {mean[4]:.2f}")
    print(f"   saved: {mean[5]:.2f} ms with each pose waited for at its first read, {mean[6]:.2f} with all after the update list; "
          f"1 ms or more in {mean[7]:.0f} % of the frames; poses not read {mean[8]:.1f}")
    places = {}
    for _, m in lines:
        for name, reads, ms in PLACE.findall(m.group(12)):
            r = places.setdefault(name, [0.0, 0.0])
            r[0] += int(m.group(1)) * float(reads) / frames
            r[1] += int(m.group(1)) * float(ms) / frames
    for name, (reads, ms) in sorted(places.items(), key=lambda p: -p[1][1])[:10]:
        print(f"   {name}: {reads:.1f} first reads, {ms:.2f} ms still waited")
for kind in ("all", "over 40 ms"):
    lines = [m for _, m in people if m.group(2) == kind]
    if frames := sum(int(m.group(1)) for m in lines):
        mean = [sum(int(m.group(1)) * float(m.group(k)) for m in lines) / frames for k in range(3, 8)]
        print(f"next person, frames {kind}: waited {mean[0]:.2f} ms in {mean[1]:.1f} waits, {mean[2]:.2f} with a pose not started; "
              f"a pose runs {mean[3]:.2f}, the main thread doing one saves {mean[4]:.2f}")
whole = goals.read(goals.last_run(path))
zero = whole["marks"].get("chain", 0.0)
print("\n".join(goals.goals(whole, zero + a.from_s, zero + a.to_s)))
print("by window:", " | ".join(f"{s:.0f} s {m.group(1)} x {m.group(3)} -> {m.group(8)}" for s, m in rows if m.group(2) == "over 40 ms"))

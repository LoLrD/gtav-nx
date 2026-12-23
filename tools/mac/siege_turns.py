import argparse
import datetime
import math
import os
import re
import statistics

ap = argparse.ArgumentParser()
ap.add_argument("run")
ap.add_argument("key", help="the setting the script switches every second")
ap.add_argument("--off", default="false", help="its value to compare with")
ap.add_argument("--show", default="pool-waits", help="the [tag] whose last lines to print")
a = ap.parse_args()

STAMP = re.compile(r"^\[(\S+ \S+)\]")
WORDS = re.compile(r"\[controls\] words 83DDDBE8: \S+ (\S+)")
SET = re.compile(rf"\[controls\] set {re.escape(a.key)} (\S+): (\w+)")
AUDIO = re.compile(r"(\d+) requests without data, (\d+) silent gaps")

inside, side, last, t, refused, shown, windows = False, None, None, None, 0, [], []
for line in open(os.path.join(a.run, "renut.log"), errors="replace"):
    if m := STAMP.match(line):
        t = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
    if "[bench] MARK turns" in line:
        inside = "turns_end" not in line
    if f"[{a.show}]" in line:
        shown.append(line[line.index(f"[{a.show}]"):].strip())
    if m := SET.search(line):
        side, last = m.group(1), None
        refused += m.group(2) != "true"
    elif inside and (m := WORDS.search(line)):
        now = (t, int(m.group(1), 16))
        if last and now[0] - last[0] > 0.6 and now[1] > last[1]:
            windows.append((side != a.off, 1000 * (now[0] - last[0]) / (now[1] - last[1]), now[1] - last[1]))
        last = now

fours = [windows[i:i + 4] for i in range(0, len(windows) - 3, 4)]
fours = [f for f in fours if sum(w[0] for w in f) == 2]
if len(fours) < 2:
    raise SystemExit(f"only {len(windows)} turns: not a script that switches {a.key} every second")
change = [statistics.mean(w[1] for w in f if w[0]) - statistics.mean(w[1] for w in f if not w[0]) for f in fours]
mean, error = statistics.mean(change), statistics.stdev(change) / math.sqrt(len(change))
print(f"{a.key}: {mean:+.2f} ± {error:.2f} ms a frame against {a.off}, {len(fours)} groups of four turns, {abs(mean) / error:.1f} errors")
for on in (False, True):
    ms = sorted(w[1] for w in windows if w[0] == on)
    print(f"   {'switched' if on else a.off:<9} {statistics.mean(ms):6.2f} ms a frame, {sum(w[2] for w in windows if w[0] == on)} frames; "
          f"the slowest tenth of the turns {statistics.mean(ms[-max(1, len(ms) // 10):]):.2f} ms")
path = os.path.join(a.run, "rex_profile.log")
if os.path.isfile(path):
    sound = [tuple(map(int, m)) for m in AUDIO.findall(open(path, errors="replace").read())]
    print(f"   sound in the whole run: {sum(s[0] for s in sound)} requests without data, {sum(s[1] for s in sound)} silent gaps")
if refused:
    print(f"   NOT SET {refused} times")
for line in shown[-3:]:
    print("  ", line[:600])

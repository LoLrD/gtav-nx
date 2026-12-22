import collections
import datetime
import os
import re
import statistics
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bench_threads as bt

args = [x for x in sys.argv[1:] if not x.startswith("--")]
any_scene = "--any-scene" in sys.argv[1:]
run = args[0]
log = run if os.path.isfile(run) else os.path.join(run, "renut.log")
run = os.path.dirname(log)
T = lambda s: datetime.datetime.strptime(s, "%Y-%m-%d %H:%M:%S.%f").timestamp()
STAMP = re.compile(r"^\[(\S+ \S+)\]")
LIMITS = re.compile(r"game thread's waits for the renderer per second .*?the display's refresh \d+ \(([\d.]+) ms\), the frame limiter "
                    r"\d+ \(([\d.]+) ms\), the game's own limiter \d+ \(([\d.]+) ms\)")
BINS = re.compile(r"frame pacing's bins \(a quarter ms each, bin:count\): game ((?:\d+:\d+ ?)+)")
marks, reps, scene, census, converts, limits, bins = {}, [], [], [], [], [], []
t = None
for line in open(log, errors="replace"):
    k = re.match(r"convert census \(gtav_renut_convert_census\): (.*?); the kicks' ranges", line)
    if k and t is not None:
        converts.append((t, sum(float(ms) for ms in re.findall(r"([\d.]+) ms", k.group(1)))))
        continue
    m = STAMP.match(line)
    if m:
        t = T(m.group(1))
    k = LIMITS.search(line)
    if k and t is not None:
        limits.append((t, sum(float(v) for v in k.groups())))
        continue
    k = BINS.search(line)
    if k and t is not None:
        bins.append((t, [(int(b) / 4, int(n)) for b, n in re.findall(r"(\d+):(\d+)", k.group(1))]))
        continue
    if not m:
        continue
    k = re.search(r"\[bench\] MARK ([qt]\d+_\w+?)$", line.rstrip())
    if k:
        marks[k.group(1)] = t
        continue
    k = re.search(r"\[renut\] ([\d.]+) s: (\d+) game frames .*?render thread busy ([\d.]+) ms a frame .*?GPU ([\d.]+) ms a "
                  r"frame \(\d+ frames\); (\d+) draws", line)
    if k:
        reps.append({"t": t, "len": float(k.group(1)), "frames": int(k.group(2)), "render": float(k.group(3)),
                     "gpu": float(k.group(4)), "draws": int(k.group(5))})
        continue
    k = re.search(r"\[scene\] ([\d.]+) s: people ([\d.]+) .*?cars ([\d.]+)", line)
    if k:
        scene.append((t, float(k.group(1)), float(k.group(2)), float(k.group(3))))
        continue
    k = re.search(r"census: wanted (\d+), fighting the player (\d+), people near \d+ \(police (\d+).*?cars near (\d+) "
                  r"\(helicopters (\d+).*?(in a car|on foot) at [\d.]+ m/s, dead (\d+), arrested (\d+)", line)
    if k:
        census.append((t, int(k.group(1)), int(k.group(2)), int(k.group(3)), int(k.group(4)), int(k.group(5)),
                       k.group(6), int(k.group(7)), int(k.group(8))))

WIN = re.compile(r"^==== ([\d.]+) s .*?game ([\d.]+) fps")
TH = re.compile(r'^-- thread \d+ "([^"]*)": CPU ([\d.]+)%')
prof, at = [], 0.0
for line in (open(os.path.join(run, "rex_profile.log"), errors="replace") if os.path.isfile(os.path.join(run, "rex_profile.log")) else []):
    m = WIN.match(line)
    if m:
        at += float(m.group(1))
        prof.append({"end": at, "len": float(m.group(1)), "fps": float(m.group(2)), "main": 0.0, "all": 0.0})
        continue
    m = TH.match(line)
    if m and prof:
        prof[-1]["all"] += float(m.group(2))
        if m.group(1).startswith("Main XThread"):
            prof[-1]["main"] += float(m.group(2))
have_prof = len(prof) > 3
if have_prof:
    first = min(marks.values())
    offset, _ = bt.align(prof, [(r["t"], r["frames"] / r["len"]) for r in reps if r["t"] >= first - 300])
    for p in prof:
        p["end"] += offset

windows = []
for name, start in sorted(marks.items(), key=lambda kv: kv[1]):
    if name.endswith("_end") or name + "_end" not in marks:
        continue
    end = marks[name + "_end"]
    inside = sorted([r for r in reps if r["t"] - r["len"] >= start - 0.5 and r["t"] <= end + 0.5], key=lambda r: r["t"])
    if name.startswith("q"):
        inside = inside[1:]
    if not inside:
        continue
    settled = inside[0]["t"] - inside[0]["len"]
    frames = sum(r["frames"] for r in inside)
    secs = sum(r["len"] for r in inside)
    w = {"name": name, "set": ("t_" if name.startswith("t") else "") + name.split("_", 1)[1], "frame": 1000 * secs / frames, "fps": frames / secs,
         "gpu": sum(r["gpu"] * r["frames"] for r in inside) / frames,
         "render": sum(r["render"] * r["frames"] for r in inside) / frames,
         "draws": sum(r["draws"] for r in inside) / frames}
    cv = [c[1] for c in converts if settled - 0.5 <= c[0] <= end + 0.5]
    lw = [v for at, v in limits if settled + 1.0 <= at <= end + 0.5]
    w["work"] = w["frame"] - statistics.mean(lw) / w["fps"] if lw else float("nan")
    hist = collections.Counter()
    for at, h in bins:
        if settled + 1.0 <= at <= end + 0.5:
            hist.update(dict(h))
    count, seen = sum(hist.values()), 0
    w["p99"], w["slow"] = float("nan"), 100 * sum(n for ms, n in hist.items() if ms > 45) / count if count else float("nan")
    for ms, n in sorted(hist.items()):
        seen += n
        if seen >= 0.99 * count:
            w["p99"] = ms
            break
    w["convert"] = sum(cv) / (frames * len(cv) / len(inside)) if cv else float("nan")
    sc = [s for s in scene if s[0] - s[1] >= start - 0.5 and s[0] <= end + 0.5 and s[0] >= start + 15]
    w["cars"] = statistics.mean(s[3] for s in sc) if sc else float("nan")
    w["people"] = statistics.mean(s[2] for s in sc) if sc else float("nan")
    ce = [c for c in census if settled <= c[0] <= end]
    w["fight"] = statistics.mean(c[2] for c in ce) if ce else float("nan")
    w["police"] = statistics.mean(c[3] for c in ce) if ce else float("nan")
    w["heli"] = max((c[5] for c in ce), default=0)
    w["bad"] = not any_scene and any(c[7] or c[8] or c[6] != "in a car" or c[1] < 5 for c in ce)
    pw = [p for p in prof if p["end"] - p["len"] >= settled - 1.0 and p["end"] <= end + 1.0] if have_prof else []
    w["main"] = statistics.mean(p["main"] / 100 * 1000 / p["fps"] for p in pw) if pw else float("nan")
    w["cpu"] = statistics.mean(p["all"] / 100 * 1000 / p["fps"] for p in pw) if pw else float("nan")
    windows.append(w)

print(f"{'window':<10} {'fps':>5} {'frame':>6} {'work':>5} {'p99':>5} {'>45%':>5} {'main':>5} {'cpu':>6} {'gpu':>5} {'render':>6} {'conv':>5} {'draws':>6} "
      f"{'cars':>5} {'people':>6} {'fight':>5} {'police':>6} {'heli':>4}")
for w in windows:
    print(f"{w['name']:<10} {w['fps']:5.1f} {w['frame']:6.1f} {w['work']:5.1f} {w['p99']:5.1f} {w['slow']:5.1f} {w['main']:5.1f} {w['cpu']:6.1f} {w['gpu']:5.1f} "
          f"{w['render']:6.1f} {w['convert']:5.2f} {w['draws']:6.0f} {w['cars']:5.1f} {w['people']:6.1f} {w['fight']:5.1f} "
          f"{w['police']:6.1f} {w['heli']:4d}"
          f"{'  not in the siege' if w['bad'] else ''}")

offs = [w for w in windows if w["set"] in ("off", "t_off")]
for key in ("draws", "fight", "cars"):
    v = [w[key] for w in offs if w[key] == w[key]]
    if len(v) > 1:
        print(f"steadiness of the off windows, {key}: mean {statistics.mean(v):.1f}, spread {statistics.pstdev(v) / statistics.mean(v) * 100:.1f} %")

for x in sorted({w["set"] for w in windows} - {"off", "t_off"}):
    off = "t_off" if x.startswith("t_") else "off"
    diffs = collections.defaultdict(list)
    for i, w in enumerate(windows):
        if w["set"] != x or w["bad"]:
            continue
        nb = [windows[j] for j in (i - 1, i + 1) if 0 <= j < len(windows) and windows[j]["set"] == off and not windows[j]["bad"]]
        if not nb:
            continue
        for key in ("frame", "work", "p99", "slow", "main", "cpu", "render", "convert", "draws", "cars", "fight"):
            base = statistics.mean(n[key] for n in nb)
            diffs[key].append(w[key] - base)
            diffs[key + "%"].append(100 * (w[key] - base) / base if base else 0.0)
    n = len(diffs["frame"])
    if not n:
        continue
    print(f"== {x} against its off neighbours: {n} pairs")
    for key in ("frame", "work", "p99", "slow", "main", "cpu", "render", "convert", "draws", "cars", "fight"):
        v = [d for d in diffs[key] if d == d]
        p = [d for d in diffs[key + "%"] if d == d]
        if not v:
            continue
        se = statistics.stdev(v) / len(v) ** 0.5 if len(v) > 1 else float("nan")
        print(f"   {key:<6} mean {statistics.mean(v):+6.2f} ± {se:4.2f} (median {statistics.median(v):+6.2f}; "
              f"{statistics.mean(p):+5.1f} %)")

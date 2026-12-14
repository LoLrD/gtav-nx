import argparse
import datetime
import os
import re

STAMP = re.compile(r"^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]")
MARK = re.compile(r"\[bench\] MARK (\w+)")
RENUT = re.compile(r"\[renut\] [\d.]+ s: \d+ game frames \(([\d.]+) fps\)")
WINDOW = re.compile(r"^==== ([\d.]+) s .*?game ([\d.]+) fps")
THREAD = re.compile(r'^-- thread \d+ "([^"]*)": CPU ([\d.]+)%')
GROUPS = ("Main XThread", "XT@8321B728", "XT@837C5368", "renut render", "renut stage")


def seconds(stamp):
    return datetime.datetime.strptime(stamp, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def log(path):
    found, reports = {}, []
    for line in open(path, errors="replace"):
        m = STAMP.match(line)
        if not m:
            continue
        mark = MARK.search(line)
        if mark:
            found[mark.group(1)] = seconds(m.group(1))
        report = RENUT.search(line)
        if report:
            reports.append((seconds(m.group(1)), float(report.group(1))))
    return found, reports


def align(wins, reports):
    best = None
    for shift in range(-len(wins) + 3, len(reports) - 3):
        pairs = [(w, reports[k + shift]) for k, w in enumerate(wins) if 0 <= k + shift < len(reports)]
        if len(pairs) < max(6, len(wins) // 2):
            continue
        pairs = [(w, r) for w, r in pairs if w["fps"] < 200]
        cost = sum(abs(w["fps"] - r[1]) for w, r in pairs) / len(pairs)
        if best is None or cost < best[0]:
            best = (cost, pairs)
    offsets = sorted(r[0] - w["end"] for w, r in best[1])
    return offsets[len(offsets) // 2], best[0]


def windows(path):
    out, at = [], 0.0
    for line in open(path, errors="replace"):
        m = WINDOW.match(line)
        if m:
            at += float(m.group(1))
            out.append({"end": at, "len": float(m.group(1)), "fps": float(m.group(2)), "cpu": {}})
            continue
        m = THREAD.match(line)
        if m and out:
            name = m.group(1).split("#")[0].split(" (")[0]
            group = next((g for g in GROUPS if name.startswith(g)), "other")
            out[-1]["cpu"][group] = out[-1]["cpu"].get(group, 0.0) + float(m.group(2))
    return out


def scenes(run):
    found, reports = log(os.path.join(run, "renut.log"))
    wins = windows(os.path.join(run, "rex_profile.log"))
    first = min(found.values())
    reports = [r for r in reports if r[0] >= first - 300.0]
    offset, _ = align(wins, reports)
    for w in wins:
        w["end"] += offset
    out = {}
    for name, start in found.items():
        end = found.get(name + "_end")
        if name.endswith("_end") or end is None:
            continue
        inside = [w for w in wins if w["end"] - w["len"] >= start - 1.0 and w["end"] <= end + 1.0]
        if not inside:
            continue
        frames = sum(w["fps"] * w["len"] for w in inside)
        cpu = {g: sum(w["cpu"].get(g, 0.0) * w["len"] / 100.0 for w in inside) * 1000.0 / frames for g in GROUPS + ("other",)}
        cpu["all"] = sum(cpu.values())
        out[name] = {"fps": frames / sum(w["len"] for w in inside), "cpu": cpu, "windows": len(inside)}
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("runs", nargs="+")
    a = ap.parse_args()
    results = [(run, scenes(run)) for run in a.runs]
    columns = GROUPS + ("other", "all")
    for name in results[0][1]:
        print(f"== {name}: CPU ms a frame")
        print(f"{'run':<32} {'fps':>6} " + " ".join(f"{c[:12]:>12}" for c in columns) + "  win")
        base = results[0][1][name]
        for run, found in results:
            s = found.get(name)
            if not s:
                print(f"{os.path.basename(run)[-32:]:<32} no scene")
                continue
            cells = []
            for c in columns:
                v, b = s["cpu"][c], base["cpu"][c]
                cells.append(f"{v:12.1f}" if s is base or not b else f"{v:6.1f}{100 * (v / b - 1):+5.0f}%")
            print(f"{os.path.basename(os.path.normpath(run))[-32:]:<32} {s['fps']:6.1f} " + " ".join(cells) + f"  {s['windows']:3d}")


if __name__ == "__main__":
    main()

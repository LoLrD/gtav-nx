#!/usr/bin/env python3
import argparse
import bisect
import collections
import os
import re
import statistics
import sys

import ceilings
import goals
import nro_pair
import ride

sys.path.append(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "switch"))
import pin_score

WAYS = {"fast": ride.SPEED, "slow": 9}
TURNS = ("fast", "slow", "slow", "fast", "fast", "slow")
LOOKS = 14
SAMPLED = {"main": "Main XThread", "renut": "renut render"}
THREAD = re.compile(r'^-- thread \d+ "([^"]*)": CPU')
REPORT = re.compile(r"^==== ([\d.]+) s \|.*?game ([\d.]+) fps")
PC = re.compile(r"^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)")
OUTSIDE = "outside the code"
Counts = collections.Counter[str]


def script() -> list[str]:
    road = ride.ROADS[0]
    lines = ["# The same road at 38 and at 9 m/s, 35 seconds each and three times each: the stacks of the main and the render threads, to tell what loading",
             "# the city adds to them. About 6 minutes, quits itself. Made and read by tools/mac/ride_stacks.py. Run with AB=ride_stacks"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1", "set gtav_above_30 false")] + ["invincible 1"]
    for number, way in enumerate(TURNS):
        first, second = road.legs
        lines += [road.start, "cam 0 0", "wait 3", "vehicle SULTAN", "wait 1.5", "nodrag", f"autodrive {first[0]} {WAYS[way]} {ride.STYLE}",
                  f"wait {ride.SETTLE}", f"mark {way}_{number}"]
        for look in range(LOOKS):
            if way == "fast" and look == first[1]:
                lines.append(f"autodrive {second[0]} {WAYS[way]} {ride.STYLE}")
            lines += ["pos", f"wait {ride.LOOK}"]
        lines += [f"mark {way}_{number}_end"]
    return lines + ["state", "wait 1", "quit"]


def samples_of(path: str) -> list[dict[str, collections.Counter[int]]]:
    reports: list[dict[str, collections.Counter[int]]] = []
    thread = None
    with open(path, errors="replace") as profile:
        for line in profile:
            if m := REPORT.match(line):
                thread = None
                if float(m.group(1)) > 0.0:
                    reports.append({column: collections.Counter() for column in SAMPLED} | {"fps": float(m.group(2))})
            elif line.startswith(("--", "==")):
                m = THREAD.match(line)
                thread = next((column for column, name in SAMPLED.items() if m and m.group(1).startswith(name)), None)
            elif thread and reports and (m := PC.match(line)):
                reports[-1][thread][int(m.group(1), 16)] += int(m.group(2))
    return [report for report in reports if report["fps"] > 1.0]


def show(folder: str, link_map: str, rows: int) -> None:
    functions = sorted(pin_score.functions(link_map))
    starts = [start for start, _, _ in functions]

    def name_of(pc: int) -> str:
        at = bisect.bisect_right(starts, pc) - 1
        return functions[at][2] if at >= 0 and pc < functions[at][0] + functions[at][1] else OUTSIDE

    lines = goals.last_run(os.path.join(folder, "renut.log"))
    profile = os.path.join(folder, "rex_profile.log")
    windows = nro_pair.windows_of(lines)
    first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
    misfit, cpu = nro_pair.cpu_windows(nro_pair.reports_of(profile)[1], windows, first)
    sections = nro_pair.sections_of(lines)
    print(f"the reports laid over the log with a misfit of {misfit:.2f}")
    work: dict[str, dict[str, list[float]]] = {way: {column: [] for column in SAMPLED} for way in WAYS}
    counts: dict[str, dict[str, Counts]] = {way: {column: collections.Counter() for column in SAMPLED} for way in WAYS}
    for window, report in zip(cpu, samples_of(profile), strict=True):
        way = next((name.split("_")[0] for name, section in sections.items() if nro_pair.inside([window], section, "CPU")), None)
        if way not in WAYS:
            continue
        for column in SAMPLED:
            work[way][column].append(window[column])
            for pc, times in report[column].items():
                counts[way][column][name_of(pc)] += times
    for way in WAYS:
        mine = [w for name, section in sections.items() if name.startswith(way) for w in windows if nro_pair.inside([w], section, "frame")]
        reads = [float(m.group(2)) for line in lines if (m := ride.READS.search(line)) and (stamp := nro_pair.LINE.match(line))
                 and any(name.startswith(way) and start + 10.0 <= nro_pair.seconds(stamp.group(1)) <= end + 3.0 for name, (start, end) in sections.items())]
        print(f"{way}: {len(work[way]['main'])} reports, " + ", ".join(f"{column} {statistics.mean(w[column] for w in mine):.1f}" for column in ("frame", "GPU", "render"))
              + f", draws {statistics.mean(w['draws'] for w in mine):.0f}, read {statistics.mean(reads) if reads else 0.0:.0f} MB in 15 s")
    for column in SAMPLED:
        if not all(counts[way][column] for way in WAYS):
            continue
        cost = {}
        for way in WAYS:
            total = sum(counts[way][column].values())
            cost[way] = {name: statistics.mean(work[way][column]) * times / total for name, times in counts[way][column].items()}
            print(f"\n{column} {way}: {sum(cost[way].values()):.2f} ms a frame, {total} samples", end="")
        more = {name: cost["fast"].get(name, 0.0) - cost["slow"].get(name, 0.0) for name in {*cost["fast"], *cost["slow"]}}
        print(f"\n{'what the fast ride adds, ms a frame':<80}{'fast':>7}{'slow':>7}{'more':>7}")
        for name in sorted(more, key=more.get, reverse=True)[:rows]:
            print(f"  {name[:77]:<78}{cost['fast'].get(name, 0.0):7.2f}{cost['slow'].get(name, 0.0):7.2f}{more[name]:+7.2f}")


def main() -> None:
    parser = argparse.ArgumentParser(description="What the main and the render threads do more in a fast ride than in a slow one on the same road")
    parser.add_argument("run", nargs="?", help="a folder with the logs of a run; without it the script itself is written")
    parser.add_argument("--map", help="renut.map of the build that ran")
    parser.add_argument("--rows", type=int, default=30)
    args = parser.parse_args()
    if args.run:
        show(args.run, args.map, args.rows)
        return
    with open(os.path.join(ride.HERE, "console", "ride_stacks.txt"), "w") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

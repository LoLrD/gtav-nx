#!/usr/bin/env python3
import argparse
import datetime
import os
import re

STAMP = re.compile(r"^\[(\S+ \S+)\]")
LIMITER = re.compile(r"\[controls\] cap (\w+)")
WINDOW = re.compile(r"\[renut\] ([\d.]+) s: (\d+) game frames \(([\d.]+) fps\)")
READY = re.compile(r"refreshes between ready images \(1 / 2 / 3 / 4\+\) (\d+) / (\d+) / (\d+) / (\d+)")
COUNT = re.compile(r"\[controls\] words 83DDDBE8: \S+ (\S+)")
MARK = re.compile(r"\[bench\] MARK (\w+)")
REFRESH_MS = 1000 / 60
LATE_GOAL, SECOND_GOAL_MS = 5.0, 1000 / 28


def seconds(stamp: str) -> float:
    return datetime.datetime.strptime(stamp, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def late_by_mean(ms: float) -> float:
    return 100 * min(1.0, max(0.0, (ms - 2 * REFRESH_MS) / REFRESH_MS))


def worst_second(counts: list[tuple[float, int]]) -> tuple[float, float] | None:
    worst = None
    for i, (start, first) in enumerate(counts):
        for at, frames in counts[i + 1:]:
            if at - start < 0.95:
                continue
            if at - start < 1.6 and frames > first:
                ms = 1000 * (at - start) / (frames - first)
                worst = max(worst or (0.0, 0.0), (ms, start))
            break
    return worst


def read(lines: list[str]) -> dict:
    run: dict = {"windows": [], "ready": [], "counts": [], "marks": {}, "free": False}
    now = 0.0
    for line in lines:
        if m := STAMP.match(line):
            now = seconds(m.group(1))
        if m := WINDOW.search(line):
            run["windows"].append((now - float(m.group(1)), now, 1000 * float(m.group(1)) / max(1, int(m.group(2))), int(m.group(2))))
        elif m := READY.search(line):
            run["ready"].append((now, tuple(map(int, m.groups()))))
        elif m := COUNT.search(line):
            run["counts"].append((now, int(m.group(1), 16)))
        elif m := MARK.search(line):
            run["marks"].setdefault(m.group(1), now)
        elif m := LIMITER.search(line):
            run["free"] |= m.group(1) == "0"
    return run


def goals(run: dict, start: float = 0.0, end: float = 1e12, free: bool | None = None, counted: bool = True) -> list[str]:
    lines = []
    windows = [w for w in run["windows"] if w[0] >= start - 1.0 and w[1] <= end + 1.0]
    ready = [r for at, r in run["ready"] if start + 9.0 <= at <= end + 1.0]
    if windows:
        mean = sum(ms * frames for _, _, ms, frames in windows) / sum(frames for *_, frames in windows)
        guess = f"{late_by_mean(mean):.1f} % by the mean frame of {mean:.2f} ms (CALCULATED"
        if run["free"] if free is None else free:
            lines.append(f"images held for three refreshes or more: {guess}, the limit of 30 is off)")
        elif ready:
            one, two, three, more = (sum(column) for column in zip(*ready))
            share = 100 * (three + more) / max(1, one + two + three + more)
            lines.append(f"images held for three refreshes or more: {share:.1f} % MEASURED in {len(ready)} reports, goal {LATE_GOAL:.0f} %: "
                         f"{'met' if share <= LATE_GOAL else 'NOT MET'}; {guess})")
        else:
            lines.append(f"images held for three refreshes or more: {guess}, no [display] report in it)")
    worst = worst_second([c for c in run["counts"] if start <= c[0] <= end]) if counted else None
    if worst:
        lines.append(f"worst second: {worst[0]:.1f} ms, {1000 / worst[0]:.1f} fps, {worst[1] - start if start else worst[1]:.0f} s in; goal {SECOND_GOAL_MS:.1f} ms: "
                     f"{'met' if worst[0] <= SECOND_GOAL_MS else 'NOT MET'}")
    else:
        lines.append("worst second: not counted in this run, the script has no counts a second apart")
    return lines


def last_run(path: str) -> list[str]:
    found: list[str] = []
    with open(path, errors="replace") as log:
        for line in log:
            if "Loaded config" in line:
                found = []
            found.append(line)
    return found


def main() -> None:
    parser = argparse.ArgumentParser(description="The two goals of 28.12 for a console log: images held for three refreshes, the worst second")
    parser.add_argument("log", help="a log, or a run's folder with renut.log or gtav.log")
    parser.add_argument("--after", help="count from this MARK on")
    parser.add_argument("--from-s", type=float, default=0.0, help="seconds after it")
    parser.add_argument("--to-s", type=float, default=1e9)
    arguments = parser.parse_args()
    path = arguments.log
    if os.path.isdir(path):
        path = next(os.path.join(path, name) for name in ("renut.log", "gtav.log", "last.log") if os.path.exists(os.path.join(path, name)))
    run = read(last_run(path))
    zero = run["marks"][arguments.after] if arguments.after else 0.0
    print("\n".join(goals(run, zero + arguments.from_s, zero + arguments.to_s if arguments.after else 1e12)))


if __name__ == "__main__":
    main()

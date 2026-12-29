#!/usr/bin/env python3
import argparse
import os
import re
import statistics

import goals
import nro_pair

PARTS = ("empty", "smoke", "smoke_clear", "bazooka", "bazooka_again", "bazooka_clear", "rifle", "rifle_clear", "hunt_bazooka", "hunt_rifle")
PLAYED = {"frame": 52.6, "main": 31.1, "game draw": 33.8, "renut": 22.3, "GPU": 32.2, "sound": 27.4, "particles": 6.5, "sound control": 12.0, "CPU": 186.0, "KB": 1145.0, "draws": 2420.0, "people": 26.0, "cars": 23.4}
COLUMNS = ("frame", "GPU", "draws", "KB", "people", "cars", "CPU", "main", "game draw", "renut", "sound", "particles", "sound control")
VERTICES = re.compile(r"their vertex data \d+ draws, (\d+) KB")
AFTER_MAIN = {"particles": 49, "sound control": 35}


def with_vertices(lines: list[str], windows: list[dict[str, float]]) -> None:
    current = -1
    for line in lines:
        if nro_pair.REPORT.match(line):
            current += 1
        elif current >= 0 and (m := VERTICES.search(line)):
            windows[current]["KB"] = int(m.group(1)) / max(windows[current]["frames"], 1)


def by_order(threads: dict[tuple[str, str], float]) -> dict[str, float]:
    ids = {int(number): share for (number, _), share in threads.items()}
    main_thread = min(int(number) for number, name in threads if name.startswith("Main XThread"))
    return {column: ids.get(main_thread + after, 0.0) for column, after in AFTER_MAIN.items()}


def main() -> None:
    parser = argparse.ArgumentParser(description="The parts of pier_fight.txt beside the fight played on 28.12, ms a frame")
    parser.add_argument("log", help="gtav.log of the run")
    parser.add_argument("profile", nargs="?", help="its rex_profile.log")
    arguments = parser.parse_args()
    lines = goals.last_run(arguments.log)
    windows = nro_pair.windows_of(lines)
    with_vertices(lines, windows)
    cpu = []
    if arguments.profile:
        reports = nro_pair.reports_of(arguments.profile)[1]
        first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
        cpu = nro_pair.cpu_windows(reports, windows, first)[1]
        busy = [report for report in reports if report["fps"] > 1.0]
        for window, report in zip(cpu, busy):
            window |= {column: share * 10.0 / report["fps"] for column, share in by_order(report["threads"]).items()}
    sections = nro_pair.sections_of(lines)
    scenes = nro_pair.scenes_of(lines)
    rows = {name: {column: statistics.mean(values) for column in COLUMNS
                   if (values := nro_pair.inside(windows + scenes + cpu, sections[name], column))} for name in PARTS if name in sections}
    print(" " * 15 + "".join(f"{column:>14}" for column in COLUMNS))
    for name, row in list(rows.items()) + [("played 28.12", PLAYED)]:
        print(f"{name:<15}" + "".join(f"{row[column]:14.1f}" if column in row else " " * 13 + "-" for column in COLUMNS))
    for name in ("smoke", "bazooka", "rifle"):
        if name in rows and f"{name}_clear" in rows:
            clear = rows[f"{name}_clear"]
            print(f"{name}: the particles cost " + ", ".join(f"{column} {rows[name][column] - clear[column]:+.1f}" for column in COLUMNS
                                                            if column in rows[name] and column in clear))


if __name__ == "__main__":
    main()

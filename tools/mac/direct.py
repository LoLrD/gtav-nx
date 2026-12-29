#!/usr/bin/env python3
import argparse
import os
import statistics

import ride
import versions

SIDES = ("off", "on")
ORDER = ("off", "on", "on", "off")
PARTS = ("square", "fight")
WORSE = {"square": 1.0, "fight": 2.0}
SAME = {"square": 0.3, "fight": 0.0}
WORTH = -1.0
LATE = 3.0


def script() -> list[str]:
    lines = ["# One build with its render thread and without it (renut_direct): a calm square, then the rockets of versions.txt on the pier.",
             "# About 5 minutes, quits itself. Made and read by tools/mac/direct.py. Run with AB=direct_off, then with AB=direct_on; the second",
             "# pair, on and off, only when the first one leaves the question open"]
    return lines + versions.calm() + versions.fight() + ["state", "quit"]


def verdict(runs: list[dict[str, dict[str, float]]]) -> str:
    change = {}
    for part in PARTS:
        sides = {side: [run[part] for run, was in zip(runs, ORDER) if was == side and part in run] for side in SIDES}
        if not all(sides.values()):
            return f"NOT JUDGED: {part} is missing"
        mean = {(side, column): statistics.mean(row.get(column, 0.0) for row in rows) for side, rows in sides.items() for column in ("frame", "late %", "worst s")}
        change[part] = {column: mean["on", column] - mean["off", column] for column in ("frame", "late %", "worst s")}
        print(f"{part:<8} without the render thread: " + ", ".join(f"{column} {value:+.1f}" for column, value in change[part].items()))
    if any(change[part]["frame"] >= WORSE[part] or change[part]["late %"] >= LATE for part in PARTS):
        return "KEEP THE RENDER THREAD: renut_direct = false"
    if len(runs) < len(ORDER):
        return "OPEN: make the second pair, on and then off"
    if change["fight"]["frame"] <= WORTH and change["fight"]["worst s"] <= 0.0 and change["square"]["frame"] <= SAME["square"]:
        return "TAKE IT: renut_direct = true"
    return "KEEP THE RENDER THREAD: renut_direct = false"


def main() -> None:
    parser = argparse.ArgumentParser(description="The render thread against none, in runs of one build")
    parser.add_argument("runs", nargs="*", help="folders with the logs: off, on, and on, off of a second pair; without them the script is written")
    folders = parser.parse_args().runs
    if folders:
        print("\n" + verdict(versions.show(folders, PARTS)))
        return
    with open(os.path.join(ride.HERE, "console", "direct.txt"), "w") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

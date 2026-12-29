#!/usr/bin/env python3
import argparse
import datetime
import math
import os
import random
import re
import statistics

import batch
import ceilings
import goals

SAMPLES, NEAR = "gtav_renut_reflection_map_samples", "gtav_reflection_near_m"
STATES = {"now": (1, 25), "two": (2, 25), "four": (4, 25), "near50": (1, 50), "four_near50": (4, 50)}
SCENES = {"astro": ("time 19", "tp 300 180 104.5 70"), "rockford": ("time 12", "tp -850 -150 38 120")}
ROUNDS, SETTLE, LENGTH = 7, 1.5, 2.4
STAMP = re.compile(r"^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]")
TURN = re.compile(r"\[bench\] MARK (?:price_(\w+?)__(\w+)|\w+)")
SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "console", "reflection_price.txt")


def script() -> list[str]:
    draw = random.Random(2026)
    lines = ["# What two and four samples of the reflection map and its houses up to 50 m cost: short turns on two streets that stand",
             "# still, some seven minutes, quits itself. Made and read by tools/mac/reflection_price.py"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1")]
    lines += ["invincible 1", "neverwanted 1", "set gtav_density 10", "cap 0", "mark scene_reflections"]
    for scene, (hour, place) in SCENES.items():
        lines += [hour, "freezetime 1", place, "wait 3", place, "cam 0 0", "settle 25", "wait 8"]
        for _ in range(ROUNDS):
            for state in draw.sample(list(STATES), len(STATES)):
                samples, near = STATES[state]
                lines += [f"mark price_{scene}__{state}", f"set {SAMPLES} {samples}", f"set {NEAR} {near}", f"wait {SETTLE}", ceilings.FRAMES,
                          "gpu", "cpu", f"wait {LENGTH}", ceilings.FRAMES, "gpu", "cpu"]
        for state, (samples, near) in STATES.items():
            lines += [f"set {SAMPLES} {samples}", f"set {NEAR} {near}", f"wait {SETTLE}", f"clip price_{scene}_{state} 1", "wait_clips"]
    return lines + ["mark price_end", f"set {SAMPLES} 1", f"set {NEAR} 25", "state", "cap game", "wait 0.5", "quit"]


def measure(lines: list[str]) -> dict[str, float]:
    frames, chip, work = [], [], []
    for line in lines:
        if m := ceilings.COUNT.search(line):
            stamp = datetime.datetime.strptime(STAMP.match(line).group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
            frames.append((stamp, int(m.group(1), 16)))
        elif m := batch.GPU.search(line):
            chip.append((float(m.group(1)), int(m.group(2))))
        elif m := batch.CPU.search(line):
            work.append({int(place): float(ms) for place, ms in (item.split("=") for item in m.group(1).split())})
    if len(frames) != 2 or len(chip) != 2 or len(work) != 2:
        return {}
    shown = frames[1][1] - frames[0][1]
    used = {place: ms - work[0].get(place, ms) for place, ms in work[1].items()}
    found = {"frame": (frames[1][0] - frames[0][0]) * 1000 / shown, "video chip": (chip[1][0] - chip[0][0]) / (chip[1][1] - chip[0][1])}
    found |= {name: sum(used.get(place, 0.0) for place in batch.THREADS[name]) / shown for name in ("game draw", "render", "stage")}
    return found | {"all the work": sum(used.values()) / shown}


def turns(lines: list[str]) -> list[tuple[str, str, dict[str, float]]]:
    out, here, held = [], None, []
    for line in lines:
        if m := TURN.search(line):
            if here:
                out.append((*here, measure(held)))
            here, held = ((m.group(1), m.group(2)) if m.group(1) else None), []
        elif here:
            held.append(line)
    return out


def show(folder: str) -> None:
    name = next(name for name in ("renut.log", "gtav.log", "last.log") if os.path.exists(os.path.join(folder, name)))
    found = turns(goals.last_run(os.path.join(folder, name)))
    whole = len(SCENES) * ROUNDS * len(STATES)
    print(f"{len(found)} turns of {whole}, {sum(1 for _, _, ms in found if ms)} counted; ms a frame against now, twice the error in brackets")
    for scene in SCENES:
        here = [(state, ms) for where, state, ms in found if where == scene]
        rounds = [dict(here[i:i + len(STATES)]) for i in range(0, len(here), len(STATES))]
        rounds = [one for one in rounds if len(one) == len(STATES) and all(one.values())]
        if len(rounds) < 2:
            print(f"{scene}: too few rounds")
            continue
        columns = list(rounds[0]["now"])
        print(f"{scene}: now " + ", ".join(f"{column} {statistics.mean(one['now'][column] for one in rounds):.2f}" for column in columns))
        for state in list(STATES)[1:]:
            cells = []
            for column in columns:
                apart = [one[state][column] - one["now"][column] for one in rounds]
                cells.append(f"{column} {statistics.mean(apart):+.2f} ({2 * statistics.stdev(apart) / math.sqrt(len(apart)):.2f})")
            print(f"   {state:<12}" + "  ".join(cells))


def main() -> None:
    parser = argparse.ArgumentParser(description="What the smoother and farther reflection map costs on the console")
    parser.add_argument("run", nargs="?", help="a folder with the log of a run; without it the script itself is written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    with open(SCRIPT, "w", encoding="utf-8") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
import argparse
import dataclasses
import datetime
import math
import os
import random
import re
import statistics

import batch
import ceilings
import goals


@dataclasses.dataclass(frozen=True)
class Price:
    about: str
    states: dict[str, dict[str, object]]
    scenes: dict[str, list[str]]
    each_round: dict[str, list[list[str]]]
    before: list[str]
    rounds: int
    settle: float
    length: float


def still(hour: int, place: str) -> list[str]:
    return [f"time {hour}", "freezetime 1", f"tp {place}", "wait 3", f"tp {place}", "cam 0 0", "settle 25", "wait 8"]


def reflection(samples: int, near: int) -> dict[str, object]:
    return {"gtav_renut_reflection_map_samples": samples, "gtav_reflection_near_m": near}


def pace(fps: int, mode: int, hold: int = 30) -> dict[str, object]:
    return {"cap": "game" if fps == 30 else fps, "gtav_above_30": str(fps > 30 and not (mode and hold)).lower(), "renut_lsfg_mode": mode, "renut_lsfg_dynamic_hold": hold}


CALM = ["invincible 1", "neverwanted 1"]
ROCKFORD = "-850 -150 38 120"
PRICES = {
    "reflection": Price("two and four samples of the reflection map and its houses up to 50 m",
                        {"now": reflection(1, 25), "two": reflection(2, 25), "four": reflection(4, 25), "near50": reflection(1, 50),
                         "four_near50": reflection(4, 50)},
                        {"astro": still(19, "300 180 104.5 70"), "rockford": still(12, ROCKFORD)}, {},
                        CALM + ["set gtav_density 10"], 7, 1.5, 2.4),
    "generation": Price("frame generation up to 30 and up to 60",
                        {"30": pace(30, 0), "30_generated": pace(30, 5), "60": pace(60, 0), "60_generated": pace(60, 4),
                         "60_not_held": pace(60, 4, 0)},
                        {"ride": [], "police": batch.CALM + batch.SQUARE + ["settle 25"]},
                        {"ride": [batch.drive(route) for route in ceilings.ROUTE], "police": [batch.SQUARE + ceilings.STARS + ["wait 12"]]},
                        ["invincible 1", "set renut_lsfg_performance true", "set renut_lsfg_flow 4"], 4, 2.0, 6.0),
}
STAMP = re.compile(r"^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]")
TURN = re.compile(r"\[bench\] MARK (?:price_(\w+?)__(\w+)|\w+)")
SHOWN = re.compile(r"\[controls\] shown (\d+) images of frame generation, (\d+) real, ([\d.]+) ms")
SCENE = re.compile(r"\[bench\] MARK scene_price_(\w+)")
USUAL_BEHIND_MS = 12.5
SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "console", "price_{}.txt")


def switch(state: dict[str, object]) -> list[str]:
    return [f"cap {value}" if key == "cap" else f"set {key} {value}" for key, value in state.items()]


def script(name: str) -> list[str]:
    price, draw = PRICES[name], random.Random(2026)
    first = next(iter(price.states.values()))
    lines = [f"# What {price.about} cost: short turns in one run, quits itself. Made and read by tools/mac/price.py"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1")]
    lines += price.before + ["cap 0", f"mark scene_price_{name}"]
    for scene, start in price.scenes.items():
        lines += start
        again = price.each_round.get(scene, [[]])
        for turn in range(price.rounds):
            lines += again[turn % len(again)]
            for state in draw.sample(list(price.states), len(price.states)):
                lines += [f"mark price_{scene}__{state}", *switch(price.states[state]), f"wait {price.settle}", ceilings.FRAMES, "gpu", "cpu", "shown",
                          f"wait {price.length}", ceilings.FRAMES, "gpu", "cpu", "shown"]
        for state, keys in price.states.items() if scene not in price.each_round else ():
            lines += [*switch(keys), f"wait {price.settle}", f"clip price_{scene}_{state} 1", "wait_clips"]
    return lines + ["mark price_end", *switch(first), "state", "cap game", "wait 0.5", "quit"]


def measure(lines: list[str]) -> dict[str, float]:
    frames, chip, work, images = [], [], [], []
    for line in lines:
        if m := ceilings.COUNT.search(line):
            stamp = datetime.datetime.strptime(STAMP.match(line).group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
            frames.append((stamp, int(m.group(1), 16)))
        elif m := batch.GPU.search(line):
            chip.append((float(m.group(1)), int(m.group(2))))
        elif m := batch.CPU.search(line):
            work.append({int(place): float(ms) for place, ms in (item.split("=") for item in m.group(1).split())})
        elif m := SHOWN.search(line):
            images.append((int(m.group(1)), int(m.group(2)), float(m.group(3))))
    if len(frames) != 2 or len(chip) != 2 or len(work) != 2:
        return {}
    shown = frames[1][1] - frames[0][1]
    used = {place: ms - work[0].get(place, ms) for place, ms in work[1].items()}
    found = {"frame": (frames[1][0] - frames[0][0]) * 1000 / shown, "video chip": (chip[1][0] - chip[0][0]) / (chip[1][1] - chip[0][1])}
    found |= {name: sum(used.get(place, 0.0) for place in batch.THREADS[name]) / shown for name in ("game draw", "render", "stage")}
    found["all the work"] = sum(used.values()) / shown
    if len(images) == 2:
        seconds, (made, real, behind) = frames[1][0] - frames[0][0], (b - a for a, b in zip(*images))
        found |= {"game fps": shown / seconds, "shown fps": (made or shown) / seconds, "real of shown": 100 * real / made if made else 100.0,
                  "behind": behind / made if made else USUAL_BEHIND_MS}
    return found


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
    log = next(name for name in ("renut.log", "gtav.log", "last.log") if os.path.exists(os.path.join(folder, name)))
    lines = goals.last_run(os.path.join(folder, log))
    name = next(m.group(1) for line in lines if (m := SCENE.search(line)))
    price, found = PRICES[name], turns(lines)
    first, *others = price.states
    whole = len(price.scenes) * price.rounds * len(price.states)
    print(f"{name}: {len(found)} turns of {whole}, {sum(1 for _, _, ms in found if ms)} counted; ms a frame against {first}, twice the error in brackets")
    for scene in price.scenes:
        here = [(state, ms) for where, state, ms in found if where == scene]
        rounds = [dict(here[i:i + len(price.states)]) for i in range(0, len(here), len(price.states))]
        rounds = [one for one in rounds if len(one) == len(price.states) and all(one.values())]
        if len(rounds) < 2:
            print(f"{scene}: too few rounds")
            continue
        columns = list(rounds[0][first])
        print(f"{scene}: {first} " + ", ".join(f"{column} {statistics.mean(one[first][column] for one in rounds):.2f}" for column in columns))
        for state in others:
            cells = []
            for column in columns:
                apart = [one[state][column] - one[first][column] for one in rounds]
                cells.append(f"{column} {statistics.mean(apart):+.2f} ({2 * statistics.stdev(apart) / math.sqrt(len(apart)):.2f})")
            print(f"   {state:<14}" + "  ".join(cells))


def main() -> None:
    parser = argparse.ArgumentParser(description="What the choices of the picture cost on the console, in turns inside one run")
    parser.add_argument("run", nargs="?", help="a folder with the log of a run; without it the scripts themselves are written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    for name in PRICES:
        with open(SCRIPT.format(name), "w", encoding="utf-8") as out:
            out.write("\n".join(script(name)) + "\n")


if __name__ == "__main__":
    main()

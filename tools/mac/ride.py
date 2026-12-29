#!/usr/bin/env python3
import argparse
import dataclasses
import os
import re
import statistics

import batch
import ceilings
import goals
import nro_pair

LAPS = ("old", "new", "new", "old")
SPEED, STYLE = 38, 786468
SETTLE, LOOK = 5.0, 2.5


@dataclasses.dataclass(frozen=True)
class Road:
    name: str
    start: str
    legs: tuple[tuple[str, int], ...]


ROADS = (
    Road("coast", "tp -1060.5 -595.4 17.6 125", (("-1850 -590 12", 8), ("-2600 -150 20", 8))),
    Road("centre", "tp -846.3 -106.9 37.1 301", (("-250 250 92", 10),)),
)
LONG_MS, CALM_MS = 40.0, 36.0
GROUPS = {
    "loading": (10, 11, 12, 13),
    "scene": (0, 6, 7, 8, 9, 18, 19, 20, 21),
    "drawing": (14, 15, -2),
    "sound": (22, 35),
}
SHADERS = "uam compile"
BLOCK_MS = 5.0
LAP = re.compile(r"\[bench\] MARK (?:lap_(\d)_(old|new)_(\w+)|(\w+))")
BLOCK = re.compile(r"memory block: .*? took ([\d.]+) ms")
READS = re.compile(r"\[io\] 15 s: .*?; (\d+) reads ([\d.]+) MB in [\d.]+ ms, worst ([\d.]+)")
TRAFFIC = re.compile(r"\[scene\] [\d.]+ s: people ([\d.]+) .*?cars ([\d.]+)")
PLACE = re.compile(r"\[controls\] pos ([-\d.]+) ([-\d.]+)")
COLUMNS = re.compile(r'"([^"]*?)(?: (-?\d+))?"')
CLOCK = re.compile(r"^clock ([\d.]+) (\d+)")
ROW = re.compile(r"^[\d.]+ [\d.]+ ")
HERE = os.path.dirname(os.path.abspath(__file__))


@dataclasses.dataclass(frozen=True)
class Frame:
    end: float
    ms: float
    threads: dict[str, float]
    gpu: float


@dataclasses.dataclass
class Lap:
    number: int
    way: str
    road: str
    start: float
    end: float = 0.0
    counts: list[tuple[float, int]] = dataclasses.field(default_factory=list)
    chip: list[tuple[float, int]] = dataclasses.field(default_factory=list)
    sound: list[list[int]] = dataclasses.field(default_factory=list)
    places: list[tuple[float, float, float]] = dataclasses.field(default_factory=list)
    blocks: list[tuple[float, float]] = dataclasses.field(default_factory=list)
    reads: list[float] = dataclasses.field(default_factory=list)
    cars: list[float] = dataclasses.field(default_factory=list)


def script() -> list[str]:
    old, new = ([command for factor in batch.FACTORS for command in factor[way]] for way in (1, 2))
    lines = ["# Fast driving through heavy traffic at 38 m/s, along the coast road and through the centre, the same way in every lap: two laps with",
             "# the old and two with the new ways of the batch's keys. About 6 minutes, quits itself. Made and read by tools/mac/ride.py.",
             "# Run with AB=ride. A build without the keys or the commands gpu and cpu only drives"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1", "set gtav_above_30 false")] + ["invincible 1"]
    for number, way in enumerate(LAPS):
        lines += new if way == "new" else old
        for road in ROADS:
            lines += [road.start, "cam 0 0", "wait 3", "vehicle SULTAN", "wait 1.5", "nodrag", f"autodrive {road.legs[0][0]} {SPEED} {STYLE}",
                      f"wait {SETTLE}", f"mark lap_{number}_{way}_{road.name}", ceilings.FRAMES, "gpu", "cpu"]
            for k, (to, looks) in enumerate(road.legs):
                lines += [f"autodrive {to} {SPEED} {STYLE}"] * (k > 0) + ["pos", f"wait {LOOK}"] * looks
            lines += [ceilings.FRAMES, "gpu", "cpu", "mark between"]
    return lines + old + ["state", "wait 1", "quit"]


def laps_of(lines: list[str]) -> list[Lap]:
    laps, lap = [], None
    for line in lines:
        stamp = nro_pair.LINE.match(line)
        if not stamp:
            continue
        at = nro_pair.seconds(stamp.group(1))
        if m := LAP.search(line):
            if lap:
                lap.end = at
            lap = Lap(int(m.group(1)), m.group(2), m.group(3), at) if m.group(1) else None
            laps += [lap] if lap else []
        elif not lap:
            continue
        elif m := ceilings.COUNT.search(line):
            lap.counts.append((at, int(m.group(1), 16)))
        elif m := batch.GPU.search(line):
            lap.chip.append((float(m.group(1)), int(m.group(2))))
            lap.sound.append([int(m.group(3)), *map(int, m.group(4).split())])
        elif m := PLACE.search(line):
            lap.places.append((at, float(m.group(1)), float(m.group(2))))
        elif m := BLOCK.search(line):
            lap.blocks.append((at, float(m.group(1))))
        elif m := READS.search(line):
            lap.reads.append(float(m.group(2)))
        elif m := TRAFFIC.search(line):
            lap.cars.append(float(m.group(2)))
    return laps


def frames_of(path: str, last_line: float) -> list[Frame]:
    names, frames, shift, clock = [], {}, None, 0.0
    with open(path, errors="replace") as log:
        for line in log:
            if m := CLOCK.match(line):
                clock = int(m.group(2)) / 1000.0
                shift = clock - float(m.group(1)) / 1000.0
            elif line.startswith("columns "):
                names = [int(number) if number else name for name, number in COLUMNS.findall(line)]
                names = [SHADERS if name.startswith(SHADERS) else number for (name, _), number in zip(COLUMNS.findall(line), names)]
            elif shift is not None and names and ROW.match(line):
                head, _, _, app = [[float(value) for value in part.split()] for part in line.split("|")]
                if len(head) == len(names) + 2:
                    frames[head[0]] = Frame(head[0] / 1000.0 + shift, head[1], dict(zip(names, head[2:])), app[4] / 1000.0)
    zone = round((last_line - clock) / 900.0) * 900.0
    return [dataclasses.replace(frames[end], end=frames[end].end + zone) for end in sorted(frames)]


def work_of(frame: Frame) -> dict[str, float]:
    work = {group: sum(frame.threads.get(number, 0.0) for number in numbers) for group, numbers in GROUPS.items()}
    return work | {"shaders": frame.threads.get(SHADERS, 0.0)}


def longest_run(frames: list[Frame]) -> int:
    best = now = 0
    for before, frame in zip([None, *frames], frames):
        joined = before is not None and frame.end - frame.ms / 1000.0 - before.end < 0.005
        now = (now + 1 if joined else 1) if frame.ms > LONG_MS else 0
        best = max(best, now)
    return best


def cause_of(frame: Frame, calm: dict[str, float], blocks: list[tuple[float, float]]) -> str:
    if any(ms > BLOCK_MS and frame.end - frame.ms / 1000.0 <= at <= frame.end + 0.02 for at, ms in blocks):
        return "a new block of memory"
    if frame.gpu > frame.ms - 4.0:
        return "the video chip"
    more = {group: ms - calm[group] for group, ms in work_of(frame).items()}
    return max(more, key=more.get)


def show_lap(lap: Lap) -> None:
    (began, first), (ended, last) = lap.counts[0], lap.counts[-1]
    text = f"lap {lap.number} {lap.way} {lap.road:<7} {1000 * (ended - began) / max(1, last - first):5.1f} ms"
    if len(lap.chip) > 1:
        text += f", the chip {(lap.chip[-1][0] - lap.chip[0][0]) / max(1, lap.chip[-1][1] - lap.chip[0][1]):.1f}"
    if len(lap.places) > 1:
        way = sum(((b[1] - a[1]) ** 2 + (b[2] - a[2]) ** 2) ** 0.5 for a, b in zip(lap.places, lap.places[1:]))
        text += f", {way:.0f} m at {way / (lap.places[-1][0] - lap.places[0][0]):.0f} m/s, to {lap.places[-1][1]:.0f} {lap.places[-1][2]:.0f}"
    if lap.cars:
        text += f", cars {statistics.mean(lap.cars):.0f}"
    if lap.reads:
        text += f", read {statistics.mean(lap.reads):.0f} MB in 15 s"
    if len(lap.sound) > 1:
        more = [b - a for a, b in zip(lap.sound[0], lap.sound[-1])]
        text += f", sound missing {more[0]}, left at the lowest {batch.lowest(more[1:])}"
    print(text)


def show_frames(laps: list[Lap], frames: list[Frame]) -> None:
    quiet = [frame for frame in frames if frame.ms <= CALM_MS]
    works = [work_of(frame) for frame in quiet]
    calm = {group: statistics.mean(work[group] for work in works) for group in works[0]}
    ways: dict[str, dict[str, list[float]]] = {"old": {}, "new": {}}
    print("\nframes over 40 ms, by the clock of the frame log")
    for lap in laps:
        part = [frame for frame in frames if lap.start <= frame.end <= lap.end]
        long = [frame for frame in part if frame.ms > LONG_MS]
        print(f"lap {lap.number} {lap.way} {lap.road:<7} {len(long):4}, the longest {max((frame.ms for frame in long), default=0.0):5.1f} ms, "
              f"{longest_run(part)} in a row")
        for frame in long:
            ways[lap.way].setdefault(cause_of(frame, calm, lap.blocks), []).append(frame.ms)
    print("\nby what grew most against a calm frame: how many, their mean, the milliseconds over 40, the old ways / the new")
    for cause in sorted({*ways["old"], *ways["new"]}, key=lambda name: -len(ways["old"].get(name, []))):
        cells = [f"{len(ms):4} of {statistics.mean(ms) if ms else 0.0:5.1f} ms, {sum(ms) - LONG_MS * len(ms):6.0f}" for ms in (ways[way].get(cause, []) for way in ("old", "new"))]
        print(f"  {cause:<22}" + "  /  ".join(cells))


def show(folder: str) -> None:
    lines = goals.last_run(os.path.join(folder, "renut.log"))
    laps = laps_of(lines)
    for lap in laps:
        show_lap(lap)
    path = os.path.join(folder, "rex_frames.log")
    last_line = max(nro_pair.seconds(stamp.group(1)) for line in lines if (stamp := nro_pair.LINE.match(line)))
    frames = frames_of(path, last_line) if os.path.exists(path) else []
    if frames:
        show_frames(laps, frames)


def main() -> None:
    parser = argparse.ArgumentParser(description="Fast driving through the city, frame by frame")
    parser.add_argument("run", nargs="?", help="a folder with the logs of a run; without it the script itself is written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    with open(os.path.join(HERE, "console", "ride.txt"), "w") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

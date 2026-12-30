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

KINDS = {"pole": (111, 6), "people": (112, 6), "empty": (113, 6), "box": (114, 3)}
PERIOD, FIRST_SWITCH = 21.7, 1.5
AFTER_S, LONG_MS, CALM_MS = 2.0, 40.0, 36.0
HIT = re.compile(r"\[mod crash\] hit (\d+) (\w+) street")
STATE = re.compile(r"\[bench\] MARK (old|new)_\d+")
COLUMNS = re.compile(r'"([^"]*)"')
ROW = re.compile(r"^[\d.]+ [\d.]+ ")
HERE = os.path.dirname(os.path.abspath(__file__))


@dataclasses.dataclass(frozen=True)
class Frame:
    end: float
    ms: float
    threads: dict[str, float]
    idle: float
    bodies: int
    gpu: float


@dataclasses.dataclass(frozen=True)
class Hit:
    at: float
    kind: str
    state: str


def script() -> list[str]:
    old, new = ([command for factor in batch.FACTORS for command in factor[way]] for way in (1, 2))
    lines = ["# A car at 75 km/h into a street light, into a car with people, into the same car empty and into a frozen container, at one place, every",
             "# 22 seconds, with the old and the new ways of the batch's keys by turns. About 9 minutes, quits itself. Made and read by",
             "# tools/mac/crash.py. Run with AB=crash and the mod of crash_mods"]
    lines += [line for line in ceilings.START if line not in ("god 1", "set gtav_above_30 false")]
    lines += ["invincible 1", "tp 300.0 180.0 104.0", "settle 25"]
    number = 0
    for kind, (armour, count) in KINDS.items():
        lines += [f"mark {kind}", batch.ARMOUR.format(armour), f"wait {FIRST_SWITCH}"]
        for _ in range(count):
            state = "new" if number % 2 else "old"
            lines += (new if state == "new" else old) + [f"mark {state}_{number}", f"wait {PERIOD}"]
            number += 1
        number += count % 2
    return lines + old + [batch.ARMOUR.format(100), "wait 2", "state", "quit"]


def hits_of(lines: list[str]) -> list[Hit]:
    hits, state = [], "old"
    for line in lines:
        if m := STATE.search(line):
            state = m.group(1)
        elif (m := HIT.search(line)) and (stamp := nro_pair.LINE.match(line)):
            hits.append(Hit(nro_pair.seconds(stamp.group(1)), m.group(2), state))
    return hits


def frames_of(path: str) -> list[Frame]:
    names, frames = [], {}
    with open(path, errors="replace") as log:
        for line in log:
            if line.startswith("columns "):
                names = COLUMNS.findall(line)
            elif names and ROW.match(line):
                head, idle, _, app = [[float(value) for value in part.split()] for part in line.split("|")]
                if len(head) == len(names) + 2:
                    threads: dict[str, float] = {}
                    for name, ms in zip(names, head[2:]):
                        threads[name] = threads.get(name, 0.0) + ms
                    frames[head[0]] = Frame(head[0] / 1000.0, head[1], threads, sum(idle), int(app[3]), app[4] / 1000.0 if len(app) > 4 else 0.0)
    return [frames[end] for end in sorted(frames)]


def shift_of(hits: list[Hit], frames: list[Frame]) -> float:
    long = [frame for frame in frames if frame.ms > LONG_MS]

    def caught(shift: float) -> float:
        return sum(frame.ms - LONG_MS for hit in hits for frame in long if hit.at + shift - 0.1 <= frame.end <= hit.at + shift + 1.0)

    tries = {round(frame.end - hit.at - 0.2, 1) for frame in long for hit in hits}
    return max(tries, key=caught)


def longest_run(frames: list[Frame]) -> int:
    best = now = 0
    for frame in frames:
        now = now + 1 if frame.ms > LONG_MS else 0
        best = max(best, now)
    return best


def show(folder: str) -> None:
    hits = hits_of(goals.last_run(os.path.join(folder, "renut.log")))
    frames = frames_of(os.path.join(folder, "rex_frames.log"))
    shift = shift_of(hits, frames)
    calm = [frame for frame in frames if frame.ms <= CALM_MS]
    print(f"{len(hits)} hits, {len(frames)} frames kept, {len(calm)} calm ones, mean {statistics.mean(frame.ms for frame in calm):.1f} ms")
    groups: dict[tuple[str, str], list[list[Frame]]] = {}
    for hit in hits:
        part = [frame for frame in frames if hit.at + shift - 0.1 <= frame.end <= hit.at + shift + AFTER_S]
        if not part:
            print(f"{hit.kind:<7} {hit.state}: its frames were not kept, no long frame there")
            continue
        worst = max(part, key=lambda frame: frame.ms)
        print(f"{hit.kind:<7} {hit.state}: the longest {worst.ms:5.1f} ms, over {LONG_MS:.0f} ms {sum(frame.ms > LONG_MS for frame in part):2} frames, "
              f"{longest_run(part)} in a row; in the longest: the chip {worst.gpu:.1f}, the cores idle {worst.idle:.1f}, bodies {worst.bodies}")
        groups.setdefault((hit.kind, hit.state), []).append(part)
    base: dict[str, float] = {}
    for frame in calm:
        for name, ms in frame.threads.items():
            base[name] = base.get(name, 0.0) + ms / len(calm)
    for kind in KINDS:
        long = [frame for (name, _), parts in groups.items() if name == kind for part in parts for frame in part if frame.ms > LONG_MS]
        if not long:
            continue
        more = {name: statistics.mean(frame.threads.get(name, 0.0) for frame in long) - base.get(name, 0.0) for name in base}
        print(f"{kind}: {len(long)} long frames, mean {statistics.mean(frame.ms for frame in long):.1f} ms; more work than in a calm one: "
              + ", ".join(f"{name} {ms:+.1f}" for name, ms in sorted(more.items(), key=lambda pair: -pair[1])[:7]))
    for kind in KINDS:
        worst = {state: [max(frame.ms for frame in part) for part in groups.get((kind, state), [])] for state in ("old", "new")}
        if all(worst.values()):
            print(f"{kind}: the longest frame of a hit, mean, the old keys {statistics.mean(worst['old']):.1f} ms, the new {statistics.mean(worst['new']):.1f}")


def main() -> None:
    parser = argparse.ArgumentParser(description="What a crash costs, frame by frame")
    parser.add_argument("run", nargs="?", help="a folder with the logs of a run; without it the script itself is written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    with open(os.path.join(HERE, "console", "crash.txt"), "w") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

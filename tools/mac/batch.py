#!/usr/bin/env python3
import argparse
import dataclasses
import math
import os
import random
import re
import statistics

import ceilings
import goals

KEYS = (
    ("off_screen", "gtav_ptx_screen_cull", "false", "true"),
    ("facing", "gtav_ptx_facing", "false", "true"),
    ("particles_first", "gtav_thread_particles_priority", "0", "56"),
    ("own_tasks", "gtav_main_runs_own_tasks", "false", "true"),
    ("sound_yields", "gtav_thread_audio_yields", "0", "58"),
    ("one_list", "gtav_smoke_list_once", "false", "true"),
    ("skip_clear", "gtav_smoke_skip_clear", "false", "true"),
    ("stage_poll", "banjo_deko3d_command_stage_poll_us", "200", "500"),
    ("mesh_ahead", "renut_mesh_next_prefetch", "false", "true"),
)
AMMO = ("hud_ammo", ("set gtav_hud_ammo_once false",), ("set gtav_hud_ammo_once true",))
MAIN_FIRST = ("main_first", ("set gtav_thread_main_priority 56", "set gtav_thread_waited_priority 57"),
              ("set gtav_thread_main_priority 55", "set gtav_thread_waited_priority 56"))
FACTORS = tuple((name, (f"set {key} {old}",), (f"set {key} {new}",)) for name, key, old, new in KEYS) + (MAIN_FIRST, ("nothing", (), ()))
WORTH = {"off_screen": -1.0, "particles_first": -0.5, "own_tasks": -0.5, "sound_yields": -0.3, "one_list": -1.0, "stage_poll": -0.2, "main_first": -0.5}
EDGE = ("beside_edge", ("set gtav_lod_beside_edge 0",), ("set gtav_lod_beside_edge 10",))
MOST = {"beside_edge": 0.3}
CHIP_WORTH = {"one_list": -1.5, "skip_clear": -0.3}
THREAD_WORTH = {"facing": ("game draw", -1.6), "mesh_ahead": ("render", -0.3), "hud_ammo": ("game draw", -0.3)}
HARM = 0.5
TURNS = 16
SETTLE, HALF = 0.7, 1.15
LONG_SETTLE = 1.5
FULL = 1.5
PIER = ["tp -1670.7 -1125.0 13.0 315", "cam 0 0"]
PLAZA = ["tp -1286.4 -700.1 24.3", "settle 25"]
SQUARE = ["tp 229.5 -980.5 29.5 352", "cam 0 0"]
ARMOUR = "native 82cea648 0 {}"
CALM = ["native 82ce8998 0 0 0", "native 82ce89b8 0 0"]
THREADS = {"game draw": (14,), "stage": (-2,), "particles": (46, 47, 48, 49), "main": (0,), "render": (15,), "sound": (22,), "pool A": (6, 7, 8, 9), "pool B": (18, 19, 20, 21)}
CPU = re.compile(r"\[controls\] cpu (.*)$")
GPU = re.compile(r"\[controls\] gpu ([\d.]+) ms in (\d+) frames, sound missing (\d+) times, blocks of it left ready 0 to 7:((?: \d+)+)")
BLOCKS_LEFT = 8
TURN = re.compile(r"\[bench\] MARK (?:t_(\w+)|\w+)")
SCRIPT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "console", "batch_{}.txt")


@dataclasses.dataclass(frozen=True)
class Part:
    name: str
    start: list[str]
    blocks: int
    each_block: list[list[str]]


def drive(route: tuple[str, str]) -> list[str]:
    start, end = route
    return CALM + [f"tp {start}", "cam 0 0", "wait 0.5", "vehicle SULTAN", "wait 1.5", "nodrag", f"autodrive {end} 18 786603", "wait 4"]


ON_PIER = PIER + ["settle 25", "weapon"]
RUNS = {
    "bazooka": [Part("bazooka", ON_PIER + [ARMOUR.format(104)] + ceilings.STARS + ["wait 24"], 8, [PIER + ceilings.STARS])],
    "rifle": [Part("rifle", ON_PIER + [ARMOUR.format(105)] + ceilings.STARS + ["wait 24"], 7, [PIER + ceilings.STARS])],
    "calm": [Part("on_foot", CALM + SQUARE + ["settle 25", "wait 10"], 4, [CALM + SQUARE]),
             Part("driving", [], 4, [drive(route) for route in ceilings.ROUTE])],
    "edge": [Part("plaza", CALM + PLAZA + ["wait 10"], 4, [[f"cam {turn} 0"] for turn in (0, 90, 180, 270)])],
}


def factors_of(name: str) -> tuple:
    return (EDGE, FACTORS[-1]) if name == "edge" else FACTORS + (AMMO,) * (name == "rifle")


def design(blocks: int, factors: tuple) -> list[tuple[int, ...]]:
    draw = random.Random(2026)
    turns = []
    for _ in range(blocks):
        columns = draw.sample(range(1, TURNS), len(factors))
        flips = [draw.randrange(2) for _ in factors]
        turns += [tuple((row & column).bit_count() % 2 ^ flip for column, flip in zip(columns, flips))
                  for row in draw.sample(range(TURNS), TURNS)]
    return turns


def script(name: str) -> list[str]:
    parts, factors = RUNS[name], factors_of(name)
    lines = [f"# {'One key' if name == 'edge' else 'Every key of the batch at once'}, {' and '.join(part.name for part in parts)}: short turns, each key's new way in half of them. Less",
             "# than ten minutes, quits itself. Made and read by tools/mac/batch.py. Run with AB=pier and the mod of pier_mods"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1")] + ["invincible 1", ARMOUR.format(100), "cap 0", f"mark scene_{name}"]
    lines += [command for _, old, _ in factors for command in old]
    now, turns = (0,) * len(factors), iter(design(sum(part.blocks for part in parts), factors))
    for part in parts:
        lines += part.start + [f"mark part_{part.name}"]
        for block in range(part.blocks):
            lines += part.each_block[block % len(part.each_block)]
            for _ in range(TURNS):
                bits = next(turns)
                lines.append("mark t_" + "".join(map(str, bits)))
                for (_, old, new), was, is_new in zip(factors, now, bits):
                    if was != is_new:
                        lines += new if is_new else old
                lines += [f"wait {LONG_SETTLE if name == 'edge' else SETTLE}", ceilings.FRAMES, "gpu", "cpu", f"wait {HALF}", ceilings.FRAMES, f"wait {HALF}", ceilings.FRAMES, "gpu", "cpu"]
                now = bits
        lines.append(f"mark part_{part.name}_end")
    return lines + ["mark turns_end", ARMOUR.format(100), "state", "cap game", "wait 0.5", "quit"]


def sound_by_key(lines: list[str], factors: tuple) -> None:
    missing: dict[str, list[int]] = {name: [0, 0] for name, _, _ in factors}
    left = {name: [[0] * BLOCKS_LEFT, [0] * BLOCKS_LEFT] for name, _, _ in factors}
    bits, before = None, None
    for line in lines:
        if m := GPU.search(line):
            now = [int(m.group(3)), *map(int, m.group(4).split())]
            if bits is not None and before is not None:
                more = [a - b for a, b in zip(now, before)]
                for (name, _, _), new in zip(factors, bits):
                    missing[name][new] += more[0]
                    left[name][new] = [a + b for a, b in zip(left[name][new], more[1:])]
            before = now
        elif m := TURN.search(line):
            bits = tuple(map(int, m.group(1))) if m.group(1) else None
    print("sound missing, times, the old way / the new way: " + ", ".join(f"{name} {old} / {new}" for name, (old, new) in missing.items()))
    print("sound left ready after a buffer, blocks of 5.3 ms: the lowest, and the share of buffers with fewer than 3 left")
    for name, ways in left.items():
        print(f"  {name:<16}" + " / ".join(f"{lowest(kinds)}, {100 * sum(kinds[:3]) / max(1, sum(kinds)):.2f} %" for kinds in ways))


def lowest(kinds: list[int]) -> int:
    return next((blocks for blocks, buffers in enumerate(kinds) if buffers), BLOCKS_LEFT - 1)


def chip_turns(lines: list[str]) -> list[tuple[tuple[int, ...], float | None]]:
    turns: list[tuple[tuple[int, ...], float | None]] = []
    bits, counts = None, []
    for line in lines:
        if m := GPU.search(line):
            counts.append((float(m.group(1)), int(m.group(2))))
        elif m := TURN.search(line):
            if bits is not None:
                known = len(counts) == 2 and counts[1][1] > counts[0][1]
                turns.append((bits, (counts[1][0] - counts[0][0]) / (counts[1][1] - counts[0][1]) if known else None))
            bits, counts = tuple(map(int, m.group(1))) if m.group(1) else None, []
    return turns


def work_turns(lines: list[str]) -> dict[str, list[tuple[tuple[int, ...], float | None]]]:
    turns: dict[str, list[tuple[tuple[int, ...], float | None]]] = {name: [] for name in ("all the work", *THREADS)}
    bits, counts, frames = None, [], []
    for line in lines:
        if m := CPU.search(line):
            counts.append({int(place): float(ms) for place, ms in (item.split("=") for item in m.group(1).split())})
        elif m := ceilings.COUNT.search(line):
            frames.append(int(m.group(1), 16))
        elif m := TURN.search(line):
            if bits is not None:
                shown = frames[-1] - frames[0] if frames else 0
                used = {place: ms - counts[0].get(place, ms) for place, ms in counts[-1].items()} if len(counts) == 2 and shown else {}
                for name, places in THREADS.items():
                    turns[name].append((bits, sum(used.get(place, 0.0) for place in places) / shown if used else None))
                turns["all the work"].append((bits, sum(used.values()) / shown if used else None))
            bits, counts, frames = tuple(map(int, m.group(1))) if m.group(1) else None, [], []
    return turns


def within(value: float, error: float, most: float) -> str:
    if value - 2 * error > most:
        return "TOO DEAR"
    return "cheap enough" if value + 2 * error < most else "NOT DECIDED"


def judge(value: float, error: float, worth: float) -> str:
    if value - 2 * error > 0 and value >= HARM:
        return "WORSE"
    if value + 2 * error < 0 and value <= worth:
        return "TAKE"
    return "no such gain" if value - 2 * error > worth else "NOT DECIDED"


def show_effects(title: str, turns: list, blocks: set[int], worth: dict[str, float]) -> None:
    known = {number // TURNS for number, (_, ms) in enumerate(turns) if ms}
    if len(blocks & known) < 2:
        return
    found, spread = ceilings.effects(turns, frozenset(known - blocks))
    print(f"{title}: {len(blocks & known)} blocks, one turn's spread {spread:.2f}")
    for key, (value, error) in found.items():
        note = ("must be about zero" if key == "nothing" else judge(value, error, worth[key]) if key in worth
                else within(value, error, MOST[key]) if key in MOST else "")
        print(f"   {key:<16} {value:+.2f} +- {error:.2f} ms   {note}")


def show_work(title: str, work: dict[str, list], blocks: set[int]) -> None:
    columns = {}
    for name, turns in work.items():
        known = {number // TURNS for number, (_, ms) in enumerate(turns) if ms is not None and ms > 0}
        if len(blocks & known) >= 2:
            columns[name] = ceilings.effects(turns, frozenset(known - blocks))[0]
    if not columns:
        return
    print(f"{title}, the work of the threads, ms a frame (twice the error in brackets)")
    print(" " * 17 + "".join(f"{name:>16}" for name in columns))
    for key in next(iter(columns.values())):
        thread, worth = THREAD_WORTH.get(key, (None, 0.0))
        note = f"   {thread}: {judge(*columns[thread][key], worth)}" if thread in columns else ""
        print(f"   {key:<14}" + "".join(f"{found[key][0]:+8.2f} ({2 * found[key][1]:.2f})" for found in columns.values()) + note)


def show(folder: str) -> None:
    name = next(name for name in ("renut.log", "gtav.log", "last.log") if os.path.exists(os.path.join(folder, name)))
    run = ceilings.read(os.path.join(folder, name))
    ceilings.FACTORS, ceilings.TURNS = factors_of(run["scene"]), TURNS
    parts, turns = RUNS[run["scene"]], run["turns"]
    lines = goals.last_run(os.path.join(folder, name))
    chip, work = chip_turns(lines), work_turns(lines)
    whole = sum(part.blocks for part in parts) * TURNS
    print(f"{run['scene']}: {len(turns)} turns of {whole}, {sum(1 for _, ms in turns if ms)} counted, {'finished' if run['end'] else 'NOT FINISHED'}; "
          f"refused: {', '.join(sorted(run['refused'])) or 'none'}")
    room = []
    for i in range(0, len(turns), TURNS):
        both = [(ms, gpu) for (_, ms), (_, gpu) in zip(turns[i:i + TURNS], chip[i:i + TURNS]) if ms and gpu]
        room.append(statistics.mean(ms - gpu for ms, gpu in both) if both else math.nan)
        print(f"block {i // TURNS}: frame {statistics.mean(ms for ms, _ in both):.1f}, over the video chip {room[-1]:.1f}" if both else f"block {i // TURNS}: -")
    first, held = 0, {block for block, spare in enumerate(room) if spare < FULL}
    for part in parts:
        blocks = {block for block in range(first, first + part.blocks) if block < len(room)}
        first += part.blocks
        show_effects(f"{part.name}, the frame", turns, blocks, WORTH)
        if blocks & held:
            show_effects(f"{part.name}, the frame where the chip does not hold it", turns, blocks - held, WORTH)
            show_effects(f"{part.name}, the frame where the chip holds it", turns, blocks & held, WORTH)
        show_effects(f"{part.name}, the video chip", chip, blocks, CHIP_WORTH)
        show_work(part.name, work, blocks)
    show_effects("the whole run, the frame", turns, set(range(len(room))), WORTH)
    show_work("the whole run", work, set(range(len(room))))
    sound_by_key(lines, factors_of(run["scene"]))
    profile = os.path.join(folder, "rex_profile.log")
    if os.path.exists(profile):
        with open(profile, errors="replace") as report:
            silence = ceilings.SILENCE.findall(report.read())
        print(f"sound: {sum(int(a) for a, _ in silence)} requests without data, {sum(int(b) for _, b in silence)} silent gaps in {len(silence)} reports")


def main() -> None:
    parser = argparse.ArgumentParser(description="The keys of a batch, measured in turns inside one run of the console")
    parser.add_argument("run", nargs="?", help="a folder with the log of a run; without it the scripts themselves are written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    for name in RUNS:
        with open(SCRIPT.format(name), "w") as out:
            out.write("\n".join(script(name)) + "\n")


if __name__ == "__main__":
    main()

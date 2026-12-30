#!/usr/bin/env python3
import argparse
import math
import os
import re
import statistics

import ceilings
import goals
import nro_pair
import pier
import ride

PIER = (-1670.7, -1125.0, 13.0)
BLASTS, ROCKET, EVERY = 8, 4, 2
BEFORE, FIGHT, SQUARE, CUTSCENE = 40, 62, 42, 110
VIEW, MIDDLE, SPREAD, NEAR, FAR = 155, 200.0, 32.0, 12.0, 26.0
YANKTON = """ipl plg_01 prologue01 prologue01_lod prologue01c prologue01c_lod prologue01d prologue01d_lod prologue01e
ipl prologue01e_lod prologue01f prologue01f_lod prologue01g prologue01h prologue01h_lod prologue01i prologue01i_lod
ipl prologue01j prologue01j_lod prologue01k prologue01k_lod prologue01z prologue01z_lod plg_02 prologue02
ipl prologue02_lod plg_03 prologue03 prologue03_lod prologue03b prologue03b_lod prologue03_grv_dug prologue03_grv_dug_lod
ipl prologue_grv_torch plg_04 prologue04 prologue04_lod prologue04b prologue04b_lod prologue04_cover des_protree_end
ipl des_protree_start des_protree_start_lod plg_05 prologue05 prologue05_lod prologue05b prologue05b_lod plg_06
ipl prologue06 prologue06_lod prologue06b prologue06b_lod prologue06_int prologue06_int_lod prologue06_pannel prologue06_pannel_lod
ipl prologue_m2_door prologue_m2_door_lod plg_occl_00 prologue_occl plg_rd prologuerd prologuerdb prologuerd_lod""".split("\n")
PARTS = ("square", "ride_coast", "ride_centre", "fight", "cutscene")
COLUMNS = ("frame", "GPU", "render", "draws", "KB", "people", "cars", "CPU", "main", "game draw", "renut", "sound")
MISSING = re.compile(r"(\d+) requests without data")
REPORT = re.compile(r"^==== ([\d.]+) s \|.*?game ([\d.]+) fps")
PLAYING = re.compile(r"\[scene\] cutscene playing (true|false)")
SECOND = ["wait 0.96", ceilings.FRAMES]


def blasts(seconds: int) -> list[str]:
    lines = []
    for turn in range(seconds // EVERY):
        k = turn * 3 % BLASTS
        angle, away = math.radians(MIDDLE - SPREAD + 2 * SPREAD * k / (BLASTS - 1)), NEAR + (FAR - NEAR) * (turn * 5 % BLASTS) / (BLASTS - 1)
        x, y = PIER[0] + math.cos(angle) * away, PIER[1] + math.sin(angle) * away
        lines += ceilings.STARS * (turn % 5 == 0) + [f"native 82cad958 f:{x:.1f} f:{y:.1f} f:{PIER[2]} {ROCKET} f:1.0 1 0 f:0.0"] + SECOND * EVERY
    return lines


def calm() -> list[str]:
    start = [line for line in ceilings.START if line not in ("god 1", "ammo 1", "set gtav_above_30 false")] + ["invincible 1"]
    return start + ceilings.SIEGE_PLACE + ["settle 25", "cap 0", "wait 5", "mark square"] + SECOND * SQUARE + ["mark square_end"]


def fight() -> list[str]:
    x, y, z = PIER
    place = [f"tp {x} {y} {z} 315", f"cam {VIEW} 0", "settle 25", "weapon", f"cam {VIEW} 0"]
    return place + blasts(BEFORE) + ["mark fight"] + blasts(FIGHT) + ["mark fight_end"]


def script() -> list[str]:
    lines = ["# One run for every version to compare, from 0.3.0 on, with commands alone, no mods: a calm square, the fast ride of ride.txt, a fight on",
             "# the pier with the game's own police and rockets that blow up at the same places by the clock, and the train cut scene of the prologue.",
             "# About 9 minutes, quits itself. Made and read by tools/mac/versions.py. Run with AB=nro_pair, the versions by turns, each at least twice"]
    lines += calm() + ["cap game"]
    for road in ride.ROADS:
        lines += [road.start, "cam 0 0", "wait 3", "vehicle SULTAN", "wait 1.5", "nodrag", f"autodrive {road.legs[0][0]} {ride.SPEED} {ride.STYLE}",
                  f"wait {ride.SETTLE}", f"mark ride_{road.name}"]
        for k, (to, looks) in enumerate(road.legs):
            lines += [f"autodrive {to} {ride.SPEED} {ride.STYLE}"] * (k > 0) + ["pos", *SECOND, *SECOND] * looks
        lines += ["pos", f"mark ride_{road.name}_end", "leave", "wait 1"]
    lines += fight()
    lines += ["native 82ce8998 0 0 0", "native 82ce89b8 0 0", *YANKTON, "weather SNOWLIGHT", "time 10", "tp 3360.19 -4849.67 111.8", "wait 3", "settle 30",
              "killscript prologue1", "global 81551 9", "global 81553 5", "global 76615 1", "mission prologue1", "wait 9.8", "mark film"]
    lines += (["global 81546 6"] + SECOND * 5) * 8 + SECOND * (CUTSCENE - 40)
    return lines + ["mark film_end", "state", "quit"]


def film_of(lines: list[str], section: tuple[float, float]) -> tuple[float, float] | None:
    films, start = [], None
    for line in lines:
        if (m := PLAYING.search(line)) and (stamp := nro_pair.LINE.match(line)):
            at = nro_pair.seconds(stamp.group(1))
            if m.group(1) == "true":
                start = start or at
            elif start:
                films.append((start, at))
                start = None
    films = [film for film in films + ([(start, section[1])] if start else []) if film[1] > section[0]]
    return max(films, key=lambda film: film[1] - film[0]) if films else None


def missing_of(profile: str) -> list[int]:
    counts, fps = [], 0.0
    with open(profile, errors="replace") as report:
        for line in report:
            if m := REPORT.match(line):
                fps = float(m.group(2)) if float(m.group(1)) > 0.0 else 0.0
            elif fps > 1.0 and (m := MISSING.search(line)):
                counts.append(int(m.group(1)))
    return counts


def read(folder: str) -> dict[str, dict[str, float]]:
    lines = goals.last_run(os.path.join(folder, "renut.log"))
    profile = os.path.join(folder, "rex_profile.log")
    windows = nro_pair.windows_of(lines)
    pier.with_vertices(lines, windows)
    first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
    cpu = nro_pair.cpu_windows(nro_pair.reports_of(profile)[1], windows, first)[1] if os.path.exists(profile) else []
    missing = [{"start": w["start"], "end": w["end"], "missing": float(count)} for w, count in zip(cpu, missing_of(profile))] if cpu else []
    sections = nro_pair.sections_of(lines)
    if "film" in sections and (film := film_of(lines, sections["film"])):
        sections["cutscene"] = film
    counted, rows = goals.read(lines), {}
    for part in PARTS:
        if part not in sections:
            continue
        start, end = sections[part]
        rows[part] = {column: statistics.mean(values) for column in COLUMNS
                      if (values := nro_pair.inside(windows + nro_pair.scenes_of(lines) + cpu, sections[part], column))}
        frames = [count for count in counted["counts"] if start <= count[0] <= end]
        if len(frames) > 1:
            rows[part]["frame"] = 1000.0 * (frames[-1][0] - frames[0][0]) / max(1, frames[-1][1] - frames[0][1])
        if worst := goals.worst_second(frames):
            rows[part]["worst s"] = worst[0]
        ready = [r for at, r in counted["ready"] if start + 9.0 <= at <= end + 1.0]
        if ready:
            rows[part]["late %"] = 100.0 * sum(r[2] + r[3] for r in ready) / max(1, sum(map(sum, ready)))
        if missing:
            rows[part]["missing"] = sum(w["missing"] for w in missing if w["end"] > start and w["start"] < end)
    print(f"{nro_pair.build_of(lines)} {folder}: sound missing in the whole run {sum(missing_of(profile)) if cpu else '-'}")
    return rows


def show(folders: list[str], parts: tuple[str, ...] = PARTS) -> list[dict[str, dict[str, float]]]:
    runs = [read(folder) for folder in folders]
    columns = ("frame", "late %", "worst s", "missing", *COLUMNS[1:])
    for part in parts:
        print(f"\n{part:<14}" + "".join(f"{column:>10}" for column in columns))
        for folder, rows in zip(folders, runs):
            row = rows.get(part, {})
            print(f"{os.path.basename(os.path.normpath(folder))[:13]:<14}" + "".join(f"{row[column]:10.1f}" if column in row else f"{'-':>10}" for column in columns))
    return runs


def main() -> None:
    parser = argparse.ArgumentParser(description="One scenario for every version, from 0.3.0 on")
    parser.add_argument("runs", nargs="*", help="folders with the logs of the runs, in the order they were made; without them the script itself is written")
    folders = parser.parse_args().runs
    if folders:
        show(folders)
        return
    with open(os.path.join(ride.HERE, "console", "versions.txt"), "w") as out:
        out.write("\n".join(script()) + "\n")


if __name__ == "__main__":
    main()

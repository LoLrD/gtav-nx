#!/usr/bin/env python3
import argparse
import math
import os
import re
import statistics

import ceilings
import goals
import nro_pair

TAKEN = ("reflections", "far_shadow", "sound_yields", "people_4", "voices_10db")
WORK = tuple(factor for factor in ceilings.FACTORS if factor[0] in TAKEN)
RANKS = ("gtav_thread_audio_priority", "gtav_thread_main_priority", "gtav_thread_waited_priority", "gtav_thread_job_priority")
AS_IS = (57, 56, 57, 57)
QUIET = "set gtav_audio_silence_db -55"


def ranks(*values: int) -> list[str]:
    return [f"set {key} {value}" for key, value in zip(RANKS, values)]


FULL_WORK = [command for _, now, _ in WORK for command in now]
RUNS = {
    "work": {
        "none": FULL_WORK + ranks(*AS_IS),
        "less_work": [command for _, _, away in WORK for command in away] + ranks(58, *AS_IS[1:]),
        "main_first": FULL_WORK + ranks(57, 55, 56, 57),
    },
    "sound": {
        "as_is": ranks(*AS_IS) + [QUIET],
        "sound_main": ranks(54, 55, 56, 57) + [QUIET],
        "sound_main_jobs": ranks(54, 55, 56, 56) + [QUIET],
        "quieter_45": ranks(*AS_IS) + ["set gtav_audio_silence_db -45"],
    },
}
ORDERS = {
    "work": ("none", "less_work", "main_first", "main_first", "less_work", "none", "less_work", "none", "main_first") * 2,
    "sound": ("as_is", "sound_main", "sound_main_jobs", "quieter_45", "quieter_45", "sound_main_jobs", "sound_main", "as_is") * 2,
}
PLACE = ["tp -1670.7 -1125.0 13.0 315", "cam 0 0"]
RIFLE = "native 82cea648 0 105"
WAITS = {
    "scene": re.compile(r"waits for scene jobs: \d+ waits ([\d.]+) ms"),
    "packets": re.compile(r"waits for job packets: \d+ waits ([\d.]+) ms"),
    "pool B, one": re.compile(r"waits for the task manager's single tasks: \d+ waits ([\d.]+) ms"),
    "pool B, groups": re.compile(r"waits for the task manager's task groups: \d+ waits ([\d.]+) ms"),
}
POSES = re.compile(r"\[pose-waits\] \d+ frames, all: waited ([\d.]+) ms a frame for")
PERSON = re.compile(r"\[pose-waits\] \d+ frames, all: waited ([\d.]+) ms a frame in")
MISSING = re.compile(r"(\d+) requests without data")
GAME_FPS = re.compile(r"game ([\d.]+) fps")
COLUMNS = ("frame", "GPU", "CPU", "main", "game draw", "renut", "sound", "pool A", "pool B", *WAITS, "second poses", "next person", "missing")
HERE = os.path.dirname(os.path.abspath(__file__))


def script(name: str) -> list[str]:
    states, order = RUNS[name], ORDERS[name]
    first = next(iter(states))
    lines = [f"# The rifle fight on the pier in {len(states)} states by turns of 21 seconds: {', '.join(states)}: what the frame, each of the main",
             "# thread's waits and the sound make of it. 7 to 8 minutes, quits itself. Made and read by tools/mac/pier_states.py.",
             '# Run with AB="pier pose_waits pool_jobs" and the mod of pier_mods']
    lines += [line for line in ceilings.START if line != "god 1"] + ["invincible 1", *PLACE, "settle 25", "weapon", "cap 0", RIFLE, *PLACE,
                                                                    *ceilings.STARS, "wait 20"]
    for number, state in enumerate(order):
        lines += states[state] + PLACE + ceilings.STARS + ["wait 1", f"mark {state}_{number}", "wait 10.5", *ceilings.STARS, "wait 10.5",
                                                         f"mark {state}_{number}_end"]
    return lines + states[first] + ["native 82cea648 0 100", "cap game", "state", "quit"]


def missing_of(profile: str, windows: list[dict[str, float]]) -> list[dict[str, float]]:
    with open(profile, errors="replace") as report:
        text = report.read()
    counts = [int(m.group(1)) for block in text[text.rindex("switch build"):].split("\n==== ")[1:]
              if (m := MISSING.search(block)) and float(GAME_FPS.search(block).group(1)) > 1.0]
    return [{"start": window["start"], "end": window["end"], "missing": float(count)} for window, count in zip(windows, counts)]


def waits_of(lines: list[str], windows: list[dict[str, float]]) -> list[dict[str, float]]:
    found: dict[float, dict[str, float]] = {}
    for line in lines:
        stamp = nro_pair.LINE.match(line)
        if not stamp:
            continue
        for name, pattern in WAITS.items():
            if m := pattern.search(line):
                found.setdefault(round(nro_pair.seconds(stamp.group(1)), 1), {})[name] = float(m.group(1))
        for name, pattern in (("second poses", POSES), ("next person", PERSON)):
            if m := pattern.search(line):
                found.setdefault(round(nro_pair.seconds(stamp.group(1)), 1), {})[name] = float(m.group(1))
    rows = []
    for end, values in found.items():
        near = min(windows, key=lambda window: abs(window["end"] - end))
        rows.append({"start": end - 10.0, "end": end} | {name: value / near["frames"] if name in WAITS else value for name, value in values.items()})
    return rows


def show(folder: str) -> None:
    lines = goals.last_run(os.path.join(folder, "renut.log"))
    windows = nro_pair.windows_of(lines)
    profile = os.path.join(folder, "rex_profile.log")
    reports = nro_pair.reports_of(profile)[1]
    first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
    cpu = nro_pair.cpu_windows(reports, windows, first)[1]
    rows = windows + cpu + waits_of(lines, windows) + missing_of(profile, cpu)
    sections = nro_pair.sections_of(lines)
    name = next(name for name, order in ORDERS.items() if f"{order[0]}_0" in sections)
    states, order = list(RUNS[name]), ORDERS[name]
    means: dict[str, dict[str, list[float]]] = {state: {column: [] for column in COLUMNS} for state in states}
    for number, state in enumerate(order):
        if f"{state}_{number}" not in sections:
            continue
        for column in COLUMNS:
            if values := nro_pair.inside(rows, sections[f"{state}_{number}"], column):
                means[state][column].append(statistics.mean(values))
    print(f"{'ms a frame':<16}" + "".join(f"{state:>16}" for state in states) + "".join(f"{state + ' - ' + states[0]:>32}" for state in states[1:]))
    for column in COLUMNS:
        have = {state: means[state][column] for state in states}
        if not all(have.values()):
            continue
        base = have[states[0]]
        line = f"{column:<16}" + "".join(f"{statistics.mean(values):16.2f}" for values in have.values())
        for state in states[1:]:
            values = have[state]
            spread = [statistics.variance(part) / len(part) if len(part) > 1 else math.nan for part in (values, base)]
            line += f"{statistics.mean(values) - statistics.mean(base):+22.2f} +- {math.sqrt(sum(spread)):5.2f}  "
        print(line)
    print("turns counted: " + ", ".join(f"{state} {len(means[state]['frame'])}" for state in states))


def main() -> None:
    parser = argparse.ArgumentParser(description="The rifle fight on the pier in several states beside the same fight as it is")
    parser.add_argument("run", nargs="?", help="a folder with the logs of a run; without it the script itself is written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    for name in RUNS:
        with open(os.path.join(HERE, "console", f"pier_states_{name}.txt"), "w") as out:
            out.write("\n".join(script(name)) + "\n")


if __name__ == "__main__":
    main()

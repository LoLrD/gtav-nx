#!/usr/bin/env python3
import argparse
import math
import os
import re
import statistics
import struct

import batch
import ceilings
import goals
import nro_pair
import ride
import versions

ORDER = ("0.75", "0.9", "1.0", "1.0", "0.9", "0.75")
SHORT, TRIED = "075", ("090", "100")
SETTLE = 15
SQUARE, FIGHT, REFRESH = 22, 44, 11
SCALE_NOW, REQUESTS = "native 82cf1510", "native 82cf0ed8"
PARTS = {"square": "square", "fight": "fight", "coast": "ride", "centre": "ride"}
NOISE = {"square": 0.7, "fight": 0.4, "ride": 0.5}
LIMIT, FULL_RATE = 0.5, 32.0
FREE_MB, FREE_LOSS_MB, LATE_MORE, WORST_MORE = 400.0, 60.0, 3.0, 2.0
LONG_BIN = 160
COLUMNS = ("frame", "worst s", "> 40 ms", "GPU", "main", "game draw", "renut", "CPU", "draws", "read MB", "free MB", "cars", "scale", "requests", "shaders")
SECTION = re.compile(r"(square|fight|coast|centre)_(\d)_(\d{3})")
ANSWER = re.compile(nro_pair.STAMP + r".*\[controls\] native (82CF1510|82CF0ED8): called -> ([0-9A-F]{8})")
BINS = re.compile(r"frame pacing's bins .*?: game ([\d: ]+);")
PACING = re.compile(nro_pair.STAMP + r".*frame pacing \(blur-nx.*?, ([\d.]+) s:")
READS = re.compile(nro_pair.STAMP + r".*\[io\] 15 s: .*?; \d+ reads ([\d.]+) MB")
WALK = re.compile(nro_pair.STAMP + r".*Memory: heap (\d+) MB in use of (\d+) MB")
CAMERA = re.compile(nro_pair.STAMP + r".*\[scene\] camera at ([-\d.]+) ([-\d.]+)")
REGION = re.compile(r"GPU region \d+ MB at the heap's top: \d+ blocks (\d+) MB")
RUNS = {
    "fight": "a calm square, then the rifle fight of batch_rifle.txt on the pier. About 12 minutes, quits itself. Run with\n# AB=\"pier lod_scale\" and the mod of pier_mods",
    "ride": "the fast ride of ride.txt, six laps. About 10 minutes, quits itself. Run with\n# AB=lod_scale",
}
SCRIPT = os.path.join(ride.HERE, "console", "lod_scale_{}.txt")


def tag(scale: str) -> str:
    return f"{round(100 * float(scale)):03}"


def window(part: str, number: int, scale: str, seconds: int, place: list[str], stars: list[str]) -> list[str]:
    name = f"{part}_{number}_{tag(scale)}"
    lines = [f"set gtav_lod_scale {scale}"] + place + stars + [f"wait {SETTLE}", f"mark {name}", SCALE_NOW, REQUESTS, "gpu", ceilings.FRAMES]
    for second in range(seconds):
        lines += (stars if second and second % REFRESH == 0 else []) + versions.SECOND
    return lines + [SCALE_NOW, REQUESTS, "gpu", f"mark {name}_end"]


def lap(number: int, scale: str) -> list[str]:
    lines = [f"set gtav_lod_scale {scale}"]
    for road, stand in zip(ride.ROADS, (SETTLE - ride.SETTLE - 1.5, 3)):
        name = f"{road.name}_{number}_{tag(scale)}"
        lines += ["leave", "wait 1", road.start, "cam 0 0", f"wait {stand}", "vehicle SULTAN", "wait 1.5", "nodrag",
                  f"autodrive {road.legs[0][0]} {ride.SPEED} {ride.STYLE}", f"wait {ride.SETTLE}", f"mark {name}", SCALE_NOW, REQUESTS, "gpu", ceilings.FRAMES]
        for k, (to, looks) in enumerate(road.legs):
            lines += [f"autodrive {to} {ride.SPEED} {ride.STYLE}"] * (k > 0) + [*versions.SECOND, *versions.SECOND, "wait 0.5"] * looks
        lines += [ceilings.FRAMES, SCALE_NOW, REQUESTS, "gpu", f"mark {name}_end"]
    return lines


def script(name: str) -> list[str]:
    lines = [f"# What the draw distance costs, gtav_lod_scale 0.75, 0.9 and 1.0, there and back, the sun shadows' reach 1.0 all the time, no limit of 30:",
             f"# {RUNS[name]}. Made and read by tools/mac/lod_scale.py"]
    lines += [line for line in ceilings.START if line not in ("god 1", "ammo 1")] + ["invincible 1", batch.ARMOUR.format(100), "cap 0"]
    if name == "ride":
        for number, scale in enumerate(ORDER):
            lines += lap(number, scale)
        return lines + ["leave", "state", "cap game", "wait 0.5", "quit"]
    lines += batch.CALM + batch.SQUARE + ["settle 25", "wait 20"]
    for number, scale in enumerate(ORDER):
        lines += window("square", number, scale, SQUARE, batch.SQUARE, [])
    lines += ["set gtav_lod_scale 0.75"] + batch.ON_PIER + [batch.ARMOUR.format(105)] + ceilings.STARS + ["wait 24"]
    for number, scale in enumerate(ORDER):
        lines += window("fight", number, scale, FIGHT, batch.PIER, ceilings.STARS)
    return lines + [batch.ARMOUR.format(100)] + batch.CALM + ["state", "cap game", "wait 0.5", "quit"]


def reports_of(lines: list[str]) -> list[dict[str, float]]:
    found, pacing, walk = [], None, None
    for line in lines:
        if m := PACING.match(line):
            pacing = {"start": nro_pair.seconds(m.group(1)) - float(m.group(2)), "end": nro_pair.seconds(m.group(1))}
        elif pacing and (m := BINS.search(line)):
            bins = [tuple(map(int, item.split(":"))) for item in m.group(1).split()]
            found.append(pacing | {"> 40 ms": 100.0 * sum(n for at, n in bins if at >= LONG_BIN) / max(1, sum(n for _, n in bins))})
            pacing = None
        elif m := WALK.match(line):
            at = nro_pair.seconds(m.group(1))
            walk = {"start": at, "end": at, "walk": 1.0, "free MB": float(m.group(3)) - float(m.group(2))}
        elif walk and (m := REGION.search(line)):
            found.append(walk | {"free MB": walk["free MB"] - float(m.group(1))})
            walk = None
    return found


def worst_second(counts: list[tuple[float, int]], walks: list[float]) -> float | None:
    parts: list[list[tuple[float, int]]] = [[]]
    for count in counts:
        if parts[-1] and any(parts[-1][-1][0] <= at + 0.1 and at <= count[0] for at in walks):
            parts.append([])
        parts[-1].append(count)
    found = [worst[0] for part in parts if (worst := goals.worst_second(part))]
    return max(found, default=None)


def row_of(sections: list[tuple[float, float]], reports: list[dict[str, float]], run: dict) -> dict[str, float]:
    row, seconds, frames, worst = {}, 0.0, 0, []
    for start, end in sections:
        counts = [count for count in run["counts"] if start <= count[0] <= end]
        seconds, frames = seconds + counts[-1][0] - counts[0][0], frames + counts[-1][1] - counts[0][1]
        worst.append(worst_second(counts, [report["end"] for report in reports if "walk" in report]))
    row["frame"] = 1000.0 * seconds / max(1, frames)
    row["worst s"] = max((ms for ms in worst if ms), default=math.nan)
    for column in COLUMNS[2:]:
        values = [value for section in sections for value in nro_pair.inside(reports, section, column)]
        if values:
            row[column] = statistics.mean(values)
    for column in ("read MB", "shaders"):
        values = [run[column](start, end) for start, end in sections]
        row[column] = statistics.mean(values) if column == "read MB" else sum(values)
    return row


def read(folder: str) -> dict[tuple[str, int, str], dict[str, float]]:
    log, profile = os.path.join(folder, "renut.log"), os.path.join(folder, "rex_profile.log")
    lines = goals.last_run(log)
    windows = nro_pair.windows_of(lines)
    reports = windows + nro_pair.scenes_of(lines) + reports_of(lines)
    if os.path.exists(profile):
        first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
        reports += nro_pair.cpu_windows(nro_pair.reports_of(profile)[1], windows, first)[1]
    for line in lines:
        if m := ANSWER.match(line):
            at, word = nro_pair.seconds(m.group(1)), int(m.group(3), 16)
            reports.append({"start": at, "end": at} | ({"scale": struct.unpack(">f", struct.pack(">I", word))[0]} if m.group(2) == "82CF1510" else {"requests": float(word)}))
    disk = [(nro_pair.seconds(m.group(1)), float(m.group(2))) for line in lines if (m := READS.match(line))]
    compiled = [nro_pair.seconds(m.group(1)) for line in lines if (m := nro_pair.COMPILE.match(line))]
    run = {"counts": goals.read(lines)["counts"],
           "read MB": lambda start, end: statistics.mean([mb for at, mb in disk if start + 10.0 <= at <= end + 5.0] or [math.nan]),
           "shaders": lambda start, end: sum(start <= at <= end for at in compiled)}
    grouped: dict[tuple[str, int, str], list[tuple[float, float]]] = {}
    for name, section in nro_pair.sections_of(lines).items():
        if m := SECTION.fullmatch(name):
            grouped.setdefault((PARTS[m.group(1)], int(m.group(2)), m.group(3)), []).append(section)
    print(f"{nro_pair.build_of(lines)} {folder}: {len(grouped)} windows")
    seen = [(nro_pair.seconds(m.group(1)), f"{float(m.group(2)):.0f} {float(m.group(3)):.0f}") for line in lines if (m := CAMERA.match(line))]
    for (part, number, way), sections in grouped.items():
        if part == "ride":
            print(f"lap {number} at {way}, by the camera: " + "; ".join(", ".join(at for time, at in seen if start <= time <= end) for start, end in sections))
    return {key: row_of(sections, reports, run) for key, sections in grouped.items()}


def show_row(name: str, row: dict[str, float], sign: str = "") -> None:
    print(f"{name:<14}" + "".join(f"{row[column]:>{sign}{max(9, len(column) + 1)}.{2 if column == 'scale' else 1}f}" if column in row else f"{'-':>{max(9, len(column) + 1)}}" for column in COLUMNS))


def mean_of(rows: list[dict[str, float]]) -> dict[str, float]:
    known = {column: [row[column] for row in rows if column in row] for column in COLUMNS}
    return {column: statistics.mean(values) for column, values in known.items() if values and (len(values) == len(rows) or column == "free MB")}


def error_of(part: str, ways: dict[str, list[dict[str, float]]]) -> dict[str, float]:
    same = [[row["frame"] for row in rows if row["run"] == run] for rows in ways.values() for run in {row["run"] for row in rows}]
    spare = sum(len(frames) - 1 for frames in same)
    off = sum((ms - statistics.mean(frames)) ** 2 for frames in same for ms in frames)
    spread = max(NOISE[part], math.sqrt(off / spare)) if spare else NOISE[part]
    return {way: spread * math.sqrt(1 / len(rows) + 1 / len(ways[SHORT])) for way, rows in ways.items()}


def judge(part: str, way: str, ways: dict[str, list[dict[str, float]]], error: float, limit: float) -> tuple[bool | None, str]:
    now, short = mean_of(ways[way]), mean_of(ways[SHORT])
    more = now["frame"] - short["frame"]
    fits = more + 2 * error <= limit or part == "square" and now["frame"] + 2 * error <= FULL_RATE
    dear = more - 2 * error > limit and not (part == "square" and now["frame"] - 2 * error <= FULL_RATE)
    against = []
    if "free MB" in now and "free MB" in short and (now["free MB"] < FREE_MB or short["free MB"] - now["free MB"] > FREE_LOSS_MB):
        against.append("memory")
    if part == "ride" and now.get("> 40 ms", 0.0) - short.get("> 40 ms", 0.0) > LATE_MORE:
        against.append("frames over 40 ms")
    if min(row["worst s"] for row in ways[way]) - max(row["worst s"] for row in ways[SHORT]) >= WORST_MORE:
        against.append("the worst second")
    verdict = "TOO DEAR" if dear or against else "FITS" if fits else "NOT DECIDED: run it again and give both folders"
    return (False if dear or against else True if fits else None), verdict + (f" ({', '.join(against)})" if against else "")


def show(folders: list[str], reserve: dict[str, float]) -> None:
    runs = [read(folder) for folder in folders]
    answers: dict[str, list[bool | None]] = {way: [] for way in TRIED}
    for part in dict.fromkeys(PARTS.values()):
        rows = [(number, way, row | {"run": which}) for which, run in enumerate(runs) for (name, number, way), row in run.items() if name == part]
        ways = {way: [row for _, one, row in rows if one == way] for way in (SHORT, *TRIED)}
        if not all(ways.values()):
            for way in TRIED:
                answers[way].append(None)
            print(f"\n{part}: not in these runs")
            continue
        print(f"\n{part:<14}" + "".join(f"{column:>{max(9, len(column) + 1)}}" for column in COLUMNS))
        for number, way, row in rows:
            show_row(f"{way} #{number}", row)
            if way != "100" and abs(row.get("scale", 0.0) - int(way) / 100) > 0.01:
                print(f"   the game drew at {row.get('scale', math.nan):.2f}, not at {int(way) / 100}: do not count this run")
        errors, limit, short = error_of(part, ways), reserve.get(part, LIMIT), mean_of(ways[SHORT])
        for way in TRIED:
            now = mean_of(ways[way])
            show_row(f"{way} - {SHORT}", {column: now[column] - short[column] for column in now if column in short}, "+")
        for way in TRIED:
            fits, verdict = judge(part, way, ways, errors[way], limit)
            answers[way].append(fits)
            now = mean_of(ways[way])["frame"]
            print(f"{way}: {now - short['frame']:+.2f} +- {2 * errors[way]:.2f} ms, {1000 / short['frame']:.1f} -> {1000 / now:.1f} fps, may cost {limit:.1f}: {verdict}")
    taken = next((way for way in reversed(TRIED) if all(answers[way])), None)
    unknown = [way for way in TRIED if None in answers[way] and False not in answers[way]]
    print(f"\nthe farthest that fits everywhere: {taken or SHORT}" + (f"; not decided yet: {', '.join(unknown)}" if unknown else ""))


def main() -> None:
    parser = argparse.ArgumentParser(description="The price of the draw distance on the console: 0.75, 0.9 and 1.0")
    parser.add_argument("runs", nargs="*", help="folders with the logs of the runs; without them the scripts themselves are written")
    parser.add_argument("--reserve", nargs="*", default=[], metavar="PART=MS",
                        help="how much faster than 0.3.0 this build is at 0.75 by versions.py, in square, fight and ride; 0.5 ms where it is not known")
    arguments = parser.parse_args()
    if arguments.runs:
        show(arguments.runs, {part: float(ms) for part, ms in (item.split("=") for item in arguments.reserve)})
        return
    for name in RUNS:
        with open(SCRIPT.format(name), "w") as out:
            out.write("\n".join(script(name)) + "\n")


if __name__ == "__main__":
    main()

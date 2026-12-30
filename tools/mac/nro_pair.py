import argparse
import datetime
import re
import statistics

import goals

STAMP = r"\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]"
LINE = re.compile(STAMP)
BUILD = re.compile(r"(?:switch|pc) build ([0-9a-f]+)")
MARK = re.compile(STAMP + r".*\[bench\] MARK (\w+)")
REPORT = re.compile(STAMP + r".*\[renut\] ([\d.]+) s: (\d+) game frames .*?render thread busy ([\d.]+) ms.*?GPU ([\d.]+) ms a frame")
DRAWS = re.compile(r"draw sources: (\d+) immediate")
WAITS = re.compile(r"waits for the renderer per second")
WAIT = re.compile(r"\(([\d.]+) ms\)")
NO_MODS = "set gtav_mods_memory_mb 0: false"
SCENE = re.compile(STAMP + r".*\[scene\] ([\d.]+) s: people ([\d.]+).*?cars ([\d.]+)")
PLACE = re.compile(STAMP + r".*\[controls\] pos ([-\d.]+) ([-\d.]+)")
COMPILE = re.compile(STAMP + r".*\[deko3d\] uam: compile")
PROFILE = re.compile(r"==== ([\d.]+) s \|.*?game ([\d.]+) fps \| CPU total (\d+)%")
THREAD = re.compile(r'-- thread (\d+) "([^"]*)": CPU ([\d.]+)%')
THREADS = {"main": "Main XThread", "game draw": "XT@8321B728", "renut": "renut render", "sound": "XT@837C5368"}
LOG_COLUMNS = ("frame", "busy", "render", "GPU", "draws", "people", "cars")
CPU_COLUMNS = ("main", "game draw", "renut", "sound", "CPU")
EDGE_S = 0.5


def seconds(stamp: str) -> float:
    return datetime.datetime.strptime(stamp, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def runs(path: str) -> list[list[str]]:
    found: list[list[str]] = []
    with open(path, errors="replace") as log:
        for line in log:
            if "Loaded config" in line or not found:
                found.append([])
            found[-1].append(line)
    return [run for run in found if any("MARK mods_off" in line for line in run)]


def build_of(lines: list[str]) -> str:
    return next(m.group(1)[:8] for line in lines if (m := BUILD.search(line)))


def windows_of(lines: list[str]) -> list[dict[str, float]]:
    windows: list[dict[str, float]] = []
    for line in lines:
        if m := REPORT.match(line):
            end, length, frames = seconds(m.group(1)), float(m.group(2)), int(m.group(3))
            windows.append({"start": end - length, "end": end, "frames": frames, "frame": 1000.0 * length / max(frames, 1),
                            "render": float(m.group(4)), "GPU": float(m.group(5))})
        elif windows and (m := DRAWS.search(line)):
            windows[-1]["draws"] = int(m.group(1)) / max(windows[-1]["frames"], 1)
        elif windows and WAITS.search(line):
            waits = sum(float(ms) for ms in WAIT.findall(line))
            windows[-1]["busy"] = windows[-1]["frame"] * (1.0 - waits / 1000.0)
    return windows


def scenes_of(lines: list[str]) -> list[dict[str, float]]:
    found = [m for line in lines if (m := SCENE.match(line))]
    return [{"start": seconds(m.group(1)) - float(m.group(2)), "end": seconds(m.group(1)), "people": float(m.group(3)),
             "cars": float(m.group(4))} for m in found]


def reports_of(path: str) -> tuple[str, list[dict]]:
    build, reports = "", []
    with open(path, errors="replace") as profile:
        for line in profile:
            if not build and (m := BUILD.search(line)):
                build = m.group(1)[:8]
            elif m := PROFILE.match(line):
                reports.append({"length": float(m.group(1)), "fps": float(m.group(2)), "total": float(m.group(3)), "threads": {}})
            elif reports and (m := THREAD.match(line)):
                reports[-1]["threads"][m.group(1), m.group(2)] = float(m.group(3))
    return build, [report for report in reports if report["length"] > 0.0]


def busiest(reports: list[dict], name: str) -> tuple[str, str]:
    totals: dict[tuple[str, str], float] = {}
    for report in reports:
        for thread, cpu in report["threads"].items():
            if thread[1].startswith(name):
                totals[thread] = totals.get(thread, 0.0) + cpu
    return max(totals, key=totals.__getitem__, default=("", name))


def frames_between(windows: list[dict[str, float]], start: float, end: float) -> float:
    return sum(w["frames"] * max(0.0, min(end, w["end"]) - max(start, w["start"])) / (w["end"] - w["start"]) for w in windows)


def misfit(reports: list[dict], windows: list[dict[str, float]], start: float) -> float:
    errors, at = [], start
    for report in reports:
        end = at + report["length"]
        if at >= windows[0]["start"] and end <= windows[-1]["end"]:
            errors.append((frames_between(windows, at, end) / report["length"] - report["fps"]) ** 2)
        at = end
    return statistics.mean(errors) if len(errors) > 5 else float("inf")


def cpu_windows(reports: list[dict], windows: list[dict[str, float]], first: float) -> tuple[float, list[dict[str, float]]]:
    offset = min((step / 10 for step in range(-50, 200)), key=lambda o: misfit(reports, windows, first + o))
    names = {column: busiest(reports, prefix) for column, prefix in THREADS.items()}
    found, at = [], first + offset
    for report in reports:
        end = at + report["length"]
        if report["fps"] > 1.0:
            per_frame = 10.0 / report["fps"]
            found.append({"start": at, "end": end, "CPU": report["total"] * per_frame}
                         | {column: report["threads"].get(thread, 0.0) * per_frame for column, thread in names.items()})
        at = end
    return misfit(reports, windows, first + offset) ** 0.5, found


def inside(windows: list[dict[str, float]], section: tuple[float, float], column: str) -> list[float]:
    return [w[column] for w in windows if column in w and w["start"] >= section[0] - EDGE_S and w["end"] <= section[1] + EDGE_S]


def sections_of(lines: list[str]) -> dict[str, tuple[float, float]]:
    marks = {m.group(2): seconds(m.group(1)) for line in lines if (m := MARK.match(line))}
    return {name: (start, marks[f"{name}_end"]) for name, start in marks.items() if f"{name}_end" in marks}


def table(run: dict) -> dict[str, dict[str, float]]:
    return {name: {column: statistics.mean(values) for column in LOG_COLUMNS + CPU_COLUMNS
                   if (values := inside(run["log"] + run["scenes"] + run["cpu"], section, column))}
            for name, section in run["sections"].items()}


def read(lines: list[str], profiles: dict[str, list[dict]]) -> dict:
    build, windows = build_of(lines), windows_of(lines)
    first = seconds(next(m.group(1) for line in lines if (m := LINE.match(line))))
    fit, cpu = cpu_windows(profiles[build], windows, first) if build in profiles else (0.0, [])
    sections = sections_of(lines)
    compiled = {name: sum(1 for line in lines if (m := COMPILE.match(line)) and a <= seconds(m.group(1)) <= b)
                for name, (a, b) in sections.items()}
    return {"build": build, "log": windows, "scenes": scenes_of(lines), "cpu": cpu, "fit": fit, "sections": sections,
            "compiled": compiled, "mods": not any(NO_MODS in line for line in lines), "route": route_of(lines, sections["drive"])}


def route_of(lines: list[str], drive: tuple[float, float]) -> list[str]:
    return [f"{float(m.group(2)):.0f} {float(m.group(3)):.0f}" for line in lines
            if (m := PLACE.match(line)) and seconds(m.group(1)) >= drive[0] - EDGE_S]


def row(name: str, values: dict[str, float], columns: tuple[str, ...]) -> str:
    return f"{name:<22}" + "".join(f"{values[c]:>10.1f}" if c in values else f"{'-':>10}" for c in columns)


def difference(a: dict[str, float], b: dict[str, float]) -> dict[str, float]:
    return {column: a[column] - b[column] for column in a if column in b}


def middle(a: dict[str, float], b: dict[str, float]) -> dict[str, float]:
    return {column: (a[column] + b[column]) / 2 for column in a if column in b}


def show(run: dict, rows: dict[str, dict[str, float]]) -> None:
    columns = LOG_COLUMNS + CPU_COLUMNS
    print(f"\n{run['build']}: ms a frame; the threads' CPU by rex_profile.log" + (f", fitted within {run['fit']:.1f} fps" if run["cpu"] else ": none"))
    print(f"{'':<22}" + "".join(f"{c:>10}" for c in columns))
    for name, values in rows.items():
        print(row(name, values, columns) + (f"   {run['compiled'][name]} shaders compiled" if run["compiled"][name] else ""))
    print(row("shadows 1.0 - 0.75", difference(rows["shadow_100"], middle(rows["shadow_75a"], rows["shadow_75b"])), columns))
    print(row("  noise: 75b - 75a", difference(rows["shadow_75b"], rows["shadow_75a"]), columns))
    if run["mods"]:
        print(row("mods on - off", difference(rows["shadow_75b"], rows["mods_off"]), columns))
    else:
        print("no Lua mods in this build: mods_off is one more window as it is")
    print("drive: " + ", ".join(run["route"]))


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("log", help="gtav.log of the console with the runs of nro_pair.txt")
    parser.add_argument("profiles", nargs="*", help="rex_profile.log and rex_profile.prev.log of the same runs")
    arguments = parser.parse_args()
    profiles = dict(reports_of(path) for path in arguments.profiles)
    found = [read(lines, profiles) for lines in runs(arguments.log)]
    tables = [table(run) for run in found]
    for run, lines in zip(found, runs(arguments.log)):
        for name in ("shadow_100", "drive"):
            print(f"{run['build']} {name}: " + goals.goals(goals.read(lines), *run["sections"][name], True)[0])
    for run, rows in zip(found, tables):
        show(run, rows)
    if len(found) < 2:
        return
    print(f"\n{found[-2]['build']} - {found[-1]['build']}, the same place and the same drive")
    for name in ("shadow_75a", "shadow_75b", "mods_off", "shadow_100", "drive"):
        print(row(name, difference(tables[-2][name], tables[-1][name]), LOG_COLUMNS + CPU_COLUMNS))
    played = difference(tables[-2]["shadow_100"], middle(tables[-1]["shadow_75a"], tables[-1]["shadow_75b"]))
    print(row("shadows 1.0 - 0.75", played, LOG_COLUMNS + CPU_COLUMNS))
    if found[-2]["mods"] != found[-1]["mods"]:
        print("the mods run in one of the two: without them compare mods_off and drive only")


if __name__ == "__main__":
    main()

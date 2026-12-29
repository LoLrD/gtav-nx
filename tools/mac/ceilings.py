import argparse
import dataclasses
import datetime
import math
import os
import random
import re
import statistics

import goals
import nro_pair

FACTORS = (
    ("reflections", ("set gtav_reflection_every 2",), ("set gtav_reflection_every 100000",)),
    ("far_shadow", ("set gtav_shadow_cascade3_every 2",), ("set gtav_shadow_cascade3_every 100000",)),
    ("sound_yields", ("set gtav_thread_audio_priority 57",), ("set gtav_thread_audio_priority 58",)),
    ("people_4", ("set gtav_ped_full_updates 12",), ("set gtav_ped_full_updates 4",)),
    ("voices_10db", ("set gtav_audio_silence_db -55",), ("set gtav_audio_silence_db -10",)),
    ("occlusion", ("native 82cea648 0 100",), ("native 82cea648 0 101",)),
    ("nothing", (), ()),
)
RULES = {
    "reflections": (-0.4, -0.4),
    "far_shadow": (-0.6, -0.3),
    "sound_yields": (-0.4, -0.2),
    "people_4": (-0.6, -0.3),
    "voices_10db": (-1.5, -0.7),
    "occlusion": (0.0, 1.0),
}
AGAINST = 0.5
OCCLUSION = 5
TURNS = 8
STILL_M = 25.0
FRAMES = "words 83DDDBE8"
START = """8 settle 20
killscript flow_controller
killscript replay_controller
killscript restrictedareas
killscript prologue1
freeroam
weather EXTRASUNNY
time 13
god 1
ammo 1
set gtav_lod_scale 0.75
set gtav_shadow_cascade_scale 1.0
set gtav_above_30 false
wait 1""".split("\n")
STARS = ["native 82ce8998 0 5 0", "native 82ce89b8 0 0"]
WANTED = ["code WANTED_UP", "wait 0.96"] * 5
SIEGE_PLACE = ["tp 229.5 -980.5 29.5 352", "cam 0 0"]
ROUTE = (("-246.5 -663.2 32.6 219", "-650 -950 20"), ("-639.3 -971.4 20.8 349", "-540 -210 37"), ("-622.9 -471.9 34.1 331", "250 -300 50"),
         ("-200 -542 35.1 344", "430 -1000 29"))


@dataclasses.dataclass(frozen=True)
class Scene:
    about: str
    start: list[str]
    blocks: int
    settle: float
    half: float
    left_out: frozenset[str]
    each_turn: list[str]

    def each_block(self, block: int) -> list[str]:
        if self.each_turn:
            return SIEGE_PLACE + STARS
        if block % 2:
            return ["pos", "repair"]
        start, end = ROUTE[block // 2 % len(ROUTE)]
        return ["pos", f"tp {start}", "cam 0 0", "wait 0.5", "vehicle SULTAN", "wait 1.5", "nodrag", *STARS, f"autodrive {end} 30 786468", "wait 3",
                "pos"]


SCENES = {
    "siege": Scene("a five-star siege on foot, the hero shoots all the time",
                   SIEGE_PLACE + ["settle 20", "weapon"] + WANTED + ["cap 0"] + (SIEGE_PLACE + STARS + ["shoot 9000", "wait 10"]) * 4,
                   24, 0.45, 1.1, frozenset(), ["shoot 3600"]),
    "chase": Scene("a five-star chase through the city at up to 108 km/h",
                   ["tp -200.0 -542.0 35.1 344", "cam 0 0", "settle 20", "vehicle SULTAN", "wait 3", "nodrag", "radio 255"] + WANTED
                   + ["cap 0", f"autodrive {ROUTE[-1][1]} 30 786468", "wait 12"],
                   30, 0.35, 0.8, frozenset({"reflections", "far_shadow"}), []),
}
STAMP = re.compile(r"^\[(\S+ \S+)\]")
MARK = re.compile(r"\[bench\] MARK (\w+)")
COUNT = re.compile(r"\[controls\] words 83DDDBE8: \S+ (\S+)")
SWITCHED = re.compile(r"\[mod occlusion\] (on|off)")
SET = re.compile(r"\[controls\] (?:set (\S+) \S+: (\w+)|native (\w+): (.*?) ->)")
PLACE = re.compile(r"\[controls\] pos ([-\d.]+) ([-\d.]+)")
SCENE = re.compile(r"\[bench\] MARK scene_(\w+)")
PEOPLE = re.compile(r"\[scene\] [\d.]+ s: people ([\d.]+).*?cars ([\d.]+)")
RATES = re.compile(r"\[render-rates\] cascade3 (\d+) full (\d+) skipped, reflection (\d+) full (\d+) skipped")
PACING = re.compile(nro_pair.STAMP + r".*frame pacing.*?([\d.]+) s: \d+ game frames, mean ([\d.]+) ms.*?percentiles ([\d.]+) / ([\d.]+) / ([\d.]+) / ([\d.]+) ms, the longest ([\d.]+)")
HELD = ("hold_none", "hold_all")
LONG_MS = (33.4, 40.0)
SILENCE = re.compile(r"(\d+) requests without data, (\d+) silent gaps")


def design(scene: Scene) -> list[tuple[int, ...]]:
    draw = random.Random(2026)
    turns: list[tuple[int, ...]] = []
    for block in range(scene.blocks):
        columns = draw.sample(range(1, TURNS), len(FACTORS))
        flips = [draw.randrange(2) for _ in FACTORS]
        for row in draw.sample(range(TURNS), TURNS):
            bits = [(row & column).bit_count() % 2 ^ flip for column, flip in zip(columns, flips)]
            if block < scene.blocks // 2:
                bits[OCCLUSION] = 0
            turns.append(tuple(0 if name in scene.left_out else bit for (name, _, _), bit in zip(FACTORS, bits)))
    return turns


def held() -> list[str]:
    lines = [command for _, on, _ in FACTORS for command in on]
    for name in HELD:
        lines += [command for i, (_, _, off) in enumerate(FACTORS) if name == "hold_all" and i != OCCLUSION for command in off]
        lines += ["wait 1", f"mark {name}"] + (SIEGE_PLACE + STARS + ["shoot 11000"] + ["wait 0.95", FRAMES] * 10) * 2 + [f"mark {name}_end"]
    return lines


def script(name: str) -> list[str]:
    scene = SCENES[name]
    lines = [f"# What kinds of work cost in {scene.about}: short turns, each kind taken away in half of them, the",
             "# software occlusion in the second half of the run. The picture and the sound are wrong in some turns: these are ceilings,",
             "# not settings. About 11 minutes, quits itself. Made and read by tools/mac/ceilings.py. Run with AB=ceilings and the mods of ceilings_mods"]
    lines += START + scene.start + [f"mark scene_{name}"]
    lines += [command for _, on, _ in FACTORS for command in on]
    now = (0,) * len(FACTORS)
    for number, bits in enumerate(design(scene)):
        if number % TURNS == 0:
            lines += scene.each_block(number // TURNS)
        elif number % TURNS == TURNS // 2 and not scene.each_turn:
            lines.append("repair")
        lines.append("mark t_" + "".join(map(str, bits)))
        for (_, on, off), was, is_off in zip(FACTORS, now, bits):
            if was != is_off:
                lines += off if is_off else on
        lines += scene.each_turn + [f"wait {scene.settle}", FRAMES, f"wait {scene.half}", FRAMES, f"wait {scene.half}", FRAMES]
        now = bits
    lines.append("mark turns_end")
    return lines + (held() if scene.each_turn else []) + ["pos", "state", "cap game", "wait 0.5", "quit"]


def read(path: str) -> dict:
    run: dict = {}
    now, bits, counts = 0.0, None, []

    def close() -> None:
        if bits is not None and len(counts) > 1 and counts[-1][1] > counts[0][1]:
            run["turns"].append((bits, 1000 * (counts[-1][0] - counts[0][0]) / (counts[-1][1] - counts[0][1])))
        elif bits is not None:
            run["turns"].append((bits, None))

    with open(path, errors="replace") as log:
        for line in log:
            if "Loaded config" in line or not run:
                run = {"scene": "siege", "places": [], "switched": 0, "turns": [], "refused": set(), "people": [], "cars": [], "rates": [], "end": False}
                bits, counts = None, []
            if m := STAMP.match(line):
                now = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
            if m := MARK.search(line):
                close()
                bits, counts = None, []
                if m.group(1).startswith("t_"):
                    bits = tuple(map(int, m.group(1)[2:]))
                run["end"] |= m.group(1) == "turns_end"
                if m := SCENE.search(line):
                    run["scene"] = m.group(1)
            elif m := PLACE.search(line):
                run["places"].append((float(m.group(1)), float(m.group(2))))
            elif m := SET.search(line):
                if m.group(1) and m.group(2) != "true" or m.group(3) and m.group(4) != "called":
                    run["refused"].add(m.group(1) or m.group(3))
            elif bits is None:
                continue
            elif SWITCHED.search(line):
                run["switched"] += 1
            elif m := COUNT.search(line):
                counts.append((now, int(m.group(1), 16)))
            elif m := PEOPLE.search(line):
                run["people"].append(float(m.group(1)))
                run["cars"].append(float(m.group(2)))
            elif m := RATES.search(line):
                run["rates"].append(tuple(map(int, m.groups())))
    return run


def solve(matrix: list[list[float]], right: list[list[float]]) -> list[list[float]]:
    size = len(matrix)
    rows = [a + b for a, b in zip(matrix, right)]
    for i in range(size):
        best = max(range(i, size), key=lambda k: abs(rows[k][i]))
        rows[i], rows[best] = rows[best], rows[i]
        rows[i] = [value / rows[i][i] for value in rows[i]]
        for k in range(size):
            if k != i:
                rows[k] = [a - rows[k][i] * b for a, b in zip(rows[k], rows[i])]
    return [row[size:] for row in rows]


def effects(turns: list[tuple[tuple[int, ...], float | None]], left_out: frozenset[int]) -> tuple[dict[str, tuple[float, float]], float]:
    known = [(number // TURNS, bits, ms) for number, (bits, ms) in enumerate(turns) if ms and number // TURNS not in left_out]
    blocks = sorted({block for block, _, _ in known})
    used = [i for i in range(len(FACTORS)) if len({bits[i] for _, bits, _ in known}) == 2]
    rows = [[float(bits[i]) for i in used] + [float(block == b) for b in blocks] for block, bits, _ in known]
    size = len(rows[0])
    normal = [[sum(row[i] * row[j] for row in rows) for j in range(size)] for i in range(size)]
    right = [[sum(row[i] * ms for row, (_, _, ms) in zip(rows, known))] + [float(i == j) for j in range(size)] for i in range(size)]
    solved = solve(normal, right)
    values, inverse = [row[0] for row in solved], [row[1:] for row in solved]
    left = [ms - sum(a * b for a, b in zip(row, values)) for row, (_, _, ms) in zip(rows, known)]
    spread = math.sqrt(sum(value * value for value in left) / (len(known) - size))
    return {FACTORS[i][0]: (values[k], spread * math.sqrt(inverse[k][k])) for k, i in enumerate(used)}, spread


def standing(places: list[tuple[float, float]]) -> frozenset[int]:
    ends = [pair for i in range(0, len(places) - 3, 3) for pair in (places[i + 1:i + 3], places[i + 2:i + 4])]
    return frozenset(block for block, (a, b) in enumerate(ends) if math.dist(a, b) < STILL_M)


def on_the_move(value: float, error: float) -> str:
    if value - 2 * error >= 0.0 and value >= AGAINST:
        return "AGAINST: worse on the move"
    return "agrees with a gain" if value + 2 * error <= 0.0 else "nothing against it"


def verdict(name: str, value: float, error: float) -> str:
    live, shut = RULES[name]
    if name == "occlusion":
        if value + 2 * error <= shut and value <= live:
            return "TAKE: it does not pay for itself"
        return "DROP: it pays for itself" if value >= shut else "only the small occluders"
    if value <= live and abs(value) >= 2 * error:
        return "TAKE"
    if value - 2 * error > live and (value > shut or live == shut):
        return "DROP"
    if value - 2 * error > live or value <= shut and abs(value) >= 2 * error:
        return "only the small part"
    return "NOT DECIDED: the error is too large"


def longer(report: tuple[float, ...], limit: float) -> float:
    points = [(0.0, 2 * report[0] - report[1])] + list(zip((50.0, 90.0, 99.0, 99.9, 100.0), report))
    for (a, low), (b, high) in zip(points, points[1:]):
        if limit < high:
            return 100.0 - (a + (b - a) * max(0.0, limit - low) / (high - low))
    return 0.0


def show_held(folder: str, log: str) -> None:
    runs = nro_pair.runs(os.path.join(folder, log))
    sections = nro_pair.sections_of(runs[-1]) if runs else {}
    if not all(name in sections for name in HELD):
        return
    lines = runs[-1]
    profile = os.path.join(folder, "rex_profile.log")
    windows = nro_pair.windows_of(lines)
    first = nro_pair.seconds(next(m.group(1) for line in lines if (m := nro_pair.LINE.match(line))))
    cpu = nro_pair.cpu_windows(nro_pair.reports_of(profile)[1], windows, first)[1] if os.path.exists(profile) else []
    rows = nro_pair.table({"log": windows, "scenes": nro_pair.scenes_of(lines), "cpu": cpu, "sections": sections})
    for name in HELD:
        start, end = sections[name]
        reports = [tuple(map(float, m.groups()[2:])) for line in lines if (m := PACING.match(line))
                   and nro_pair.seconds(m.group(1)) - float(m.group(2)) >= start - 0.5 and nro_pair.seconds(m.group(1)) <= end + 0.5]
        print(f"{name}: " + "; ".join(goals.goals(goals.read(lines), start, end, True)))
        shares = [statistics.mean(longer(report[1:], limit) for report in reports) for limit in LONG_MS] if reports else []
        print(f"{name}: " + ", ".join(f"{column} {value:.2f}" for column, value in rows.get(name, {}).items())
              + "".join(f", longer than {limit:.0f} ms {share:.0f} %" for limit, share in zip(LONG_MS, shares)) + f" ({len(reports)} reports)")
    none, every = (rows.get(name, {}) for name in HELD)
    if "CPU" in none and "CPU" in every and none["CPU"] - every["CPU"] > 1.0:
        print(f"a millisecond of work taken away shortened the frame by {(none['frame'] - every['frame']) / (none['CPU'] - every['CPU']):.2f} ms "
              "(0.24 at the cores' wall, near 0.05 at the main thread's)")


def show(folder: str) -> None:
    names = [name for name in ("renut.log", "last.log") if os.path.exists(os.path.join(folder, name))]
    names += sorted(name for name in os.listdir(folder) if name.endswith(".log") and name not in ("rex_profile.log", "renut.log", "last.log"))
    run = read(os.path.join(folder, names[0]))
    turns = run["turns"]
    scene, chase = SCENES[run["scene"]], run["scene"] == "chase"
    still = standing(run["places"]) if chase else frozenset()
    found, spread = effects(turns, still)
    counted = [ms for _, ms in turns if ms]
    print(f"{run['scene']}: {len(turns)} turns of {scene.blocks * TURNS}, {len(counted)} counted, "
          f"{'finished' if run['end'] else 'NOT FINISHED'}; refused: {', '.join(sorted(run['refused'])) or 'none'}")
    if chase:
        print(f"the car stood in {len(still)} of {len(turns) // TURNS} blocks, they are left out")
    print(f"frame {statistics.mean(counted):.2f} ms, one turn's spread {spread:.2f}; people {statistics.mean(run['people'] or [0]):.1f}, "
          f"cars {statistics.mean(run['cars'] or [0]):.1f}")
    print("frame by blocks: " + " ".join(f"{statistics.mean(ms for _, ms in turns[i:i + TURNS] if ms):.1f}" for i in range(0, len(turns), TURNS)
                                          if any(ms for _, ms in turns[i:i + TURNS])))
    for name, (value, error) in found.items():
        judge = on_the_move(value, error) if chase else verdict(name, value, error) if name in RULES else ""
        print(f"{name:<13} {value:+.2f} +- {error:.2f} ms   " + (judge if name in RULES else "must be about zero"))
    asked = sum(a[OCCLUSION] != b[OCCLUSION] for a, b in zip([(0,) * len(FACTORS)] + [bits for bits, _ in turns], [bits for bits, _ in turns]))
    print(f"the occlusion was switched {run['switched']} times of {asked}")
    if run["rates"] and not chase:
        far, far_kept, cube, cube_kept = (sum(column) for column in zip(*run["rates"]))
        print(f"drawn in % of frames, about 25 when the switch works and 50 without it: the far shadow {100 * far / (far + far_kept):.0f}, "
              f"the reflections {100 * cube / (cube + cube_kept):.0f}")
    free = [found[name] for name in found if name not in ("occlusion", "nothing")]
    print(f"together, without the occlusion: {sum(value for value, _ in free):+.2f} +- {math.sqrt(sum(error * error for _, error in free)):.2f} ms")
    whole = goals.read(goals.last_run(os.path.join(folder, names[0])))
    scene_start = whole["marks"].get(f"scene_{run['scene']}", 0.0)
    print("all the turns: " + "; ".join(goals.goals(whole, scene_start, whole["marks"].get("turns_end", 1e12), True)))
    if not chase:
        show_held(folder, names[0])
    profile = os.path.join(folder, "rex_profile.log")
    if os.path.exists(profile):
        with open(profile, errors="replace") as report:
            text = report.read()
        silence = SILENCE.findall(text)
        print(f"sound: {sum(int(a) for a, _ in silence)} requests without data, {sum(int(b) for _, b in silence)} silent gaps in {len(silence)} reports")


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("run", nargs="?", help="a folder with the log of a run; without it the scripts themselves are written")
    folder = parser.parse_args().run
    if folder:
        show(folder)
        return
    for name in SCENES:
        with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "console", f"ceilings_{name}.txt"), "w") as out:
            out.write("\n".join(script(name)) + "\n")


if __name__ == "__main__":
    main()

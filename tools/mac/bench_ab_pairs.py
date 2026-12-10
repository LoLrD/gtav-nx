import argparse
import datetime
import re
import statistics

STAMP = r"\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]"
MARK = re.compile(STAMP + r".*\[bench\] MARK (\w+)")
HALF = (r"([\d.]+) fps, render thread ([\d.]+) ms a frame, GPU ([\d.]+) ms a frame \((\d+) s\)"
        r"(?:, CPU ([\d.]+) ms a frame \(all threads\))?(?:, ([\d.]+) draws a frame)?")
PAIR = re.compile(STAMP + r".*\[renut A/B\] (.+?) \(target (\d+)[^)]*\): on " + HALF + r".*?; off " + HALF)
METRICS = ("fps", "render", "GPU", "CPU", "draws")


def seconds(stamp: str) -> float:
    return datetime.datetime.strptime(stamp, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def half(groups: tuple) -> dict[str, float | None]:
    fps, render, gpu, length, cpu, draws = groups
    return {"fps": float(fps), "render": float(render), "GPU": float(gpu), "s": float(length),
            "CPU": float(cpu) if cpu else None, "draws": float(draws) if draws else None}


def change(on: float | None, off: float | None) -> float | None:
    if on is None or off is None or off <= 0.0:
        return None
    return 100.0 * (on - off) / off


def scene_at(marks: list[tuple[float, str]], when: float) -> str:
    name = "start"
    for at, mark in marks:
        if at > when:
            break
        name = f"after {mark[:-4]}" if mark.endswith("_end") else mark
    return name


def median(values: list[float | None]) -> str:
    known = [v for v in values if v is not None]
    return f"{statistics.median(known):+6.1f} %" if known else "      -"


def main() -> None:
    ap = argparse.ArgumentParser(description="[renut A/B] pairs of a renut log, each target's median over the pairs "
                                             "that saw one scene: a pair with a MARK inside it, a half shorter than "
                                             "--min-half seconds or a half under --min-draws draws a frame (a loading "
                                             "screen) is dropped")
    ap.add_argument("log")
    ap.add_argument("--min-half", type=float, default=8.0)
    ap.add_argument("--min-draws", type=float, default=100.0)
    ap.add_argument("--pairs", action="store_true", help="every kept pair too")
    a = ap.parse_args()
    marks: list[tuple[float, str]] = []
    pairs: list[tuple[float, int, str, dict, dict]] = []
    with open(a.log, errors="replace") as log:
        for line in log:
            if m := MARK.match(line):
                marks.append((seconds(m.group(1)), m.group(2)))
            elif m := PAIR.match(line):
                pairs.append((seconds(m.group(1)), int(m.group(3)), m.group(2), half(m.groups()[3:9]),
                              half(m.groups()[9:15])))
    by_target: dict[int, dict] = {}
    for end, target, name, on, off in pairs:
        entry = by_target.setdefault(target, {"name": name, "kept": [], "mark": 0, "short": 0, "load": 0})
        start = end - on["s"] - off["s"]
        if min(on["s"], off["s"]) < a.min_half:
            entry["short"] += 1
        elif any(start < at < end for at, _ in marks):
            entry["mark"] += 1
        elif min(on["draws"] or 0.0, off["draws"] or 0.0) < a.min_draws:
            entry["load"] += 1
        else:
            entry["kept"].append((scene_at(marks, start), {k: change(on[k], off[k]) for k in METRICS}, on, off))
    for target in sorted(by_target):
        entry = by_target[target]
        kept = entry["kept"]
        print(f"target {target} ({entry['name']}): {len(kept)} pairs kept, {entry['mark']} dropped for a MARK inside, "
              f"{entry['short']} for a half under {a.min_half:g} s, {entry['load']} for a half under "
              f"{a.min_draws:g} draws a frame")
        if kept:
            print("  median on vs off: " + ", ".join(f"{k} {median([p[1][k] for p in kept])}" for k in METRICS))
            scenes: dict[str, list] = {}
            for p in kept:
                scenes.setdefault(p[0], []).append(p)
            print("  by scene: " + "; ".join(f"{s} {len(ps)} (fps {median([p[1]['fps'] for p in ps]).strip()})"
                                             for s, ps in scenes.items()))
        if a.pairs:
            for scene, delta, on, off in kept:
                print(f"    {scene:<14} on {on['fps']:6.2f} fps, off {off['fps']:6.2f} fps: "
                      + ", ".join(f"{k} {delta[k]:+.1f} %" for k in METRICS if delta[k] is not None))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
import datetime
import re
import struct
import sys

STAMP = re.compile(r"^\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3})\]")
MARK = re.compile(r"\[bench\].*MARK ((?:on|off)\d+)(_end)?\s*$")
FPS = re.compile(r"\] ([\d.]+) s: (\d+) game frames \(([\d.]+) fps\)")
HELD = re.compile(r"presents held for the cadence (\d+) \(mean ([\d.]+) ms\)")
LAG = re.compile(r"input -> display ([\d.]+) ms")
GAPS = re.compile(r"refreshes between ready images \(1 / 2 / 3 / 4\+\) (\d+) / (\d+) / (\d+) / (\d+)")
WORDS = re.compile(r"\[controls\] words 83DDDC2C:\s*([0-9A-Fa-f]{8})")


def main():
    halves, current, window = {}, None, {}
    for line in open(sys.argv[1], errors="replace"):
        stamp = STAMP.match(line)
        if not stamp:
            continue
        at = datetime.datetime.fromisoformat(stamp[1]).timestamp()
        if mark := MARK.search(line):
            if not mark[2]:
                current = halves.setdefault(mark[1], {"from": at, "windows": [], "steps": []})
            elif current:
                current = None
            continue
        if current is None:
            continue
        if words := WORDS.search(line):
            current["steps"].append(1000 * struct.unpack(">f", bytes.fromhex(words[1]))[0])
        if fps := FPS.search(line):
            window = {"inside": at - float(fps[1]) >= current["from"], "seconds": float(fps[1]), "frames": int(fps[2]), "fps": float(fps[3])}
        if (held := HELD.search(line)) and not window and current["windows"]:
            current["windows"][-1]["held"] = (int(held[1]), float(held[2]))
        if (gaps := GAPS.search(line)) and window.get("inside"):
            window["gaps"] = tuple(map(int, gaps.groups()))
            window["lag"] = float(LAG.search(line)[1])
            current["windows"].append(window)
            window = {}
    print("half   fps    gaps 1/2/3/4+      uneven  input ms  held (mean ms)  game's step, ms")
    total = {"off": [], "on": []}
    for name, half in halves.items():
        for w in half["windows"]:
            total[name.rstrip("0123456789")].append(w)
            uneven = 1 - w["gaps"][1] / sum(w["gaps"])
            held = "%d (%.1f)" % w["held"] if "held" in w else "-"
            print(f"{name:5} {w['fps']:5.2f}  {'/'.join(map(str, w['gaps'])):>17}  {uneven:6.1%}  {w['lag']:8.1f}  {held:>14}")
        if half["steps"]:
            print(f"{name:5} {'':52} {min(half['steps']):.2f} to {max(half['steps']):.2f}")
    result = {}
    for state, windows in total.items():
        if not windows:
            sys.exit(f"no whole report inside the '{state}' halves")
        gaps = [sum(w["gaps"][k] for w in windows) for k in range(4)]
        capped = [w["gaps"] for w in windows if w["fps"] >= 29.3]
        near = 1 - sum(g[1] for g in capped) / sum(map(sum, capped)) if capped else None
        fps = sum(w["frames"] for w in windows) / sum(w["frames"] / w["fps"] for w in windows)
        lag = sum(w["lag"] for w in windows) / len(windows)
        result[state] = near, fps, lag
        print(f"{state:5} {fps:5.2f}  {'/'.join(map(str, gaps)):>17}  {1 - gaps[1] / sum(gaps):6.1%}  {lag:8.1f}  at 29.3 fps and above: "
              + (f"{near:.1%} of {sum(map(sum, capped))}" if capped else "none"))
    off, on = result["off"], result["on"]
    if off[0] is None or on[0] is None or off[0] < 0.03:
        print("undecided: too few uneven images in the off halves to compare")
        return
    checks = (("uneven at most 3 % and a third of off", on[0] <= 0.03 and on[0] <= off[0] / 3), ("fps at most 0.2 lower", on[1] >= off[1] - 0.2),
              ("input at most 12 ms later", on[2] <= off[2] + 12))
    for text, good in checks:
        print(("ok    " if good else "FAILED"), text)


main()

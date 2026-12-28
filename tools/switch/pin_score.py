#!/usr/bin/env python3
import argparse
import bisect
import collections
import os
import re

SETS, WAYS, LINE = 256, 3, 64
SECTION = re.compile(r"^ \.text\.(\S+)(?:\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+\S+)?\s*$")
PLACE = re.compile(r"^\s+0x([0-9a-f]+)\s+0x([0-9a-f]+)\s+\S+\s*$")
THREAD = re.compile(r'^-- thread \d+ "([^"]*)": CPU ([\d.]+)%')
PC = re.compile(r"^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)")
CLONE = re.compile(r"\.(lto_priv|constprop|isra|part)(\.\d+)?|\.\d+$")


def functions(path: str) -> list[tuple[int, int, str]]:
    found: list[tuple[int, int, str]] = []
    name, in_memory_map = "", False
    with open(path, errors="replace") as link_map:
        for line in link_map:
            if not in_memory_map:
                in_memory_map = line.startswith("Linker script and memory map")
            elif m := SECTION.match(line):
                name = CLONE.sub("", m.group(1).removeprefix("hot."))
                if m.group(2) and int(m.group(2), 16):
                    found.append((int(m.group(2), 16), int(m.group(3), 16), name))
                    name = ""
            elif name and (m := PLACE.match(line)):
                if int(m.group(1), 16):
                    found.append((int(m.group(1), 16), int(m.group(2), 16), name))
                name = ""
    return sorted(found)


def samples(path: str, thread: str, busy: float) -> collections.Counter[int]:
    found: collections.Counter[int] = collections.Counter()
    take = False
    with open(path, errors="replace") as profile:
        for line in profile:
            if line.startswith(("--", "==")):
                m = THREAD.match(line)
                take = bool(m) and m.group(1).startswith(thread) and float(m.group(2)) >= busy
            elif take and (m := PC.match(line)):
                found[int(m.group(1), 16)] += int(m.group(2))
    return found


def by_function(pcs: collections.Counter[int], code: list[tuple[int, int, str]]) -> tuple[collections.Counter[tuple[str, int]], int]:
    starts = [start for start, _, _ in code]
    found: collections.Counter[tuple[str, int]] = collections.Counter()
    lost = 0
    for pc, count in pcs.items():
        i = bisect.bisect_right(starts, pc) - 1
        if i >= 0 and pc < code[i][0] + code[i][1]:
            found[code[i][2], pc - code[i][0]] += count
        else:
            lost += count
    return found, lost


def crowded(counts: collections.Counter[tuple[str, int]], code: list[tuple[int, int, str]]) -> tuple[int, int]:
    largest: dict[str, tuple[int, int]] = {}
    for start, size, name in code:
        if size > largest.get(name, (0, 0))[1]:
            largest[name] = (start, size)
    lines: collections.Counter[int] = collections.Counter()
    absent = 0
    for (name, offset), count in counts.items():
        if name in largest:
            lines[(largest[name][0] + offset) // LINE] += count
        else:
            absent += count
    sets: dict[int, list[int]] = collections.defaultdict(list)
    for line, count in lines.items():
        sets[line % SETS].append(count)
    return sum(sum(sorted(counts_of_set, reverse=True)[WAYS:]) for counts_of_set in sets.values()), absent


def main() -> None:
    parser = argparse.ArgumentParser(description="How crowded the A57's L1 instruction cache (48 KB, 3 ways) is with a thread's code in "
                                                 "each build: the samples in the lines past the three busiest of their set")
    parser.add_argument("--profile", required=True, help="rex_profile.log of a run with AB=pin_samples")
    parser.add_argument("--ran", required=True, help="renut.map of the build that ran")
    parser.add_argument("--thread", default="renut render")
    parser.add_argument("--busy", type=float, default=30.0, help="reports with the thread busier than this %%")
    parser.add_argument("maps", nargs="+", help="renut.map of the builds to score")
    arguments = parser.parse_args()
    counts, lost = by_function(samples(arguments.profile, arguments.thread, arguments.busy), functions(arguments.ran))
    total = sum(counts.values())
    print(f"{total} samples in known functions, {lost} outside")
    for path in arguments.maps:
        crowd, absent = crowded(counts, functions(path))
        print(f"{os.path.basename(os.path.dirname(path)):32} {100 * crowd / total:5.1f} % of the samples in crowded lines, {100 * absent / total:.1f} % of them in functions this build has no place for")


if __name__ == "__main__":
    main()

import argparse
import bisect
import collections
import datetime
import os
import re
import statistics
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.dirname(HERE))
import bench_threads as bt
from switch_hot_functions import load_map

FUNCS = ("833CF8A0", "833D1B70", "833CF728", "833D1CF0")
STEP = (r"833(?:CF8A0|D1B70|CF728|D1CF0|A0858|CF570|A07D0|D07B8)|8339F658|832(?:414D0|419E0|41540|42108)|822178F0"
        r"|N_1L?8DispatchER10PPCContextPh")
WIN = re.compile(r"^==== ([\d.]+) s .*?game ([\d.]+) fps")
THREAD = re.compile(r'^-- thread \d+ "([^"]*)": CPU')
TOTAL = re.compile(r"^\s+(\d+) samples, (\d+)% waiting in the kernel")
PC = re.compile(r"^\s+[\d.]+%\s+pc image\+0x([0-9a-f]+) x(\d+)")
STAMP = re.compile(r"^\[(\S+ \S+)\]")
REPORT = re.compile(r"\[renut\] ([\d.]+) s: (\d+) game frames")
MARK = re.compile(r"\[bench\] MARK (\S+)$")
ASM = re.compile(r"^\s*([0-9a-f]+):\s+[0-9a-f]{8}\s+(\S+)\s*(.*)$")
REG = re.compile(r"\b([xwqdsbhv])(\d+)\b|\b(sp)\b")
IMAGE = "gtav-ultimate-build"
OBJDUMP = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-objdump"


def windows(path, thread):
    out, at, cur = [], 0.0, None
    for line in open(path, errors="replace"):
        m = WIN.match(line)
        if m:
            at += float(m.group(1))
            out.append({"end": at, "len": float(m.group(1)), "fps": float(m.group(2)), "total": 0, "kernel": 0.0,
                        "pcs": collections.Counter()})
            cur = None
            continue
        if line.startswith("-- thread") or line.startswith("== "):
            m = THREAD.match(line)
            cur = out[-1] if m and out and m.group(1).startswith(thread) else None
            continue
        if cur is None:
            continue
        m = TOTAL.match(line)
        if m:
            cur["total"] = int(m.group(1))
            cur["kernel"] = int(m.group(2)) / 100.0
            continue
        m = PC.match(line)
        if m:
            cur["pcs"][int(m.group(1), 16)] += int(m.group(2))
    return [w for w in out if w["total"]]


def segments(renut):
    reps, marks = [], {}
    for line in open(renut, errors="replace"):
        m = STAMP.match(line)
        if not m:
            continue
        t = datetime.datetime.strptime(m.group(1), "%Y-%m-%d %H:%M:%S.%f").timestamp()
        k = MARK.search(line.rstrip())
        if k:
            marks[k.group(1)] = t
            continue
        k = REPORT.search(line)
        if k:
            reps.append((t, int(k.group(2)) / float(k.group(1))))
    spans = [(n, marks[n], marks[n + "_end"]) for n in sorted(marks, key=marks.get) if n + "_end" in marks]
    return reps, spans


def disassemble(nro, lo, hi):
    folder = os.path.dirname(os.path.abspath(nro))
    cmd = ["docker", "run", "--rm", "-v", f"{folder}:/b:ro", IMAGE, OBJDUMP, "-D", "-b", "binary", "-m", "aarch64",
           f"--start-address={lo:#x}", f"--stop-address={hi:#x}", "/b/" + os.path.basename(nro)]
    out = subprocess.run(cmd, capture_output=True, text=True, check=True).stdout
    code = []
    for line in out.splitlines():
        m = ASM.match(line)
        if m:
            code.append((int(m.group(1), 16), m.group(2), m.group(3)))
    return code


def regs(text):
    return [m.group(3) or m.group(2) for m in REG.finditer(text)]


def kind(mn):
    if mn.startswith("prfm") or mn.startswith("prfum"):
        return "prefetch"
    if mn.startswith("ld"):
        return "load"
    if mn.startswith("st"):
        return "store"
    return "other"


def chained(code, i):
    ops = code[i][2]
    inside = ops[ops.find("[") + 1:ops.find("]")] if "[" in ops else ""
    base = regs(inside)[:1]
    if not base:
        return False
    for k in range(i - 1, max(-1, i - 17), -1):
        mn, o = code[k][1], code[k][2]
        if kind(mn) == "store" or mn.startswith("b") or mn.startswith("cmp") or mn.startswith("tst"):
            continue
        written = regs(o.split("[")[0])[:2 if mn.startswith("ldp") else 1]
        if base[0] in written:
            return kind(mn) == "load"
    return False


def pairs(a, wins, spans, offset):
    table = [(lo, hi) for lo, hi, name, _ in load_map(a.map) if re.search(a.step, name) and "cvar_reg" not in name]
    starts = [lo for lo, _ in table]
    if not table:
        sys.exit("none of the functions of --step in " + a.map)
    rows = []
    for name, t0, t1 in spans:
        ws = [w for w in wins if w["end"] + offset - w["len"] >= t0 + 0.5 and w["end"] + offset <= t1 + 1.5]
        if not ws:
            print(f"{name}: no report fits the window")
            continue
        total, inside = sum(w["total"] for w in ws), 0
        for w in ws:
            for pc, n in w["pcs"].items():
                i = bisect.bisect_right(starts, pc) - 1
                inside += n if i >= 0 and pc < table[i][1] else 0
        frame = sum(w["len"] for w in ws) * 1000.0 / sum(w["len"] * w["fps"] for w in ws)
        rows.append((name.split("_", 1)[1], inside / total * frame))
        print(f"{name:<10} frame {frame:5.1f} ms, in the iterator {inside} of {total} samples = {rows[-1][1]:.3f} "
              f"± {inside ** 0.5 / total * frame:.3f} ms a frame")
    for x in sorted({r[0] for r in rows} - {"off"}):
        d = []
        for i, (n, v) in enumerate(rows):
            nb = [rows[j][1] for j in (i - 1, i + 1) if 0 <= j < len(rows) and rows[j][0] == "off"]
            if n == x and nb:
                d.append(v - statistics.mean(nb))
        if d:
            se = statistics.stdev(d) / len(d) ** 0.5 if len(d) > 1 else float("nan")
            print(f"== {x} against its off neighbours: {len(d)} pairs, {statistics.mean(d):+.3f} ± {se:.3f} ms a frame")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("run")
    ap.add_argument("--map", required=True)
    ap.add_argument("--nro")
    ap.add_argument("--thread", default="Main XThread")
    ap.add_argument("--funcs", default=",".join(FUNCS))
    ap.add_argument("--from-report", type=int, default=3)
    ap.add_argument("--pairs", action="store_true")
    ap.add_argument("--step", default=STEP)
    a = ap.parse_args()
    wins = windows(os.path.join(a.run, "rex_profile.log"), a.thread)
    if not wins:
        sys.exit(f"no samples of \"{a.thread}\" in the profile: switch_profile_stacks was off")
    reps, spans = segments(os.path.join(a.run, "renut.log"))
    if spans and len(wins) > 6:
        offset, _ = bt.align(wins, [r for r in reps if r[0] >= spans[0][1] - 300])
    else:
        offset = None
    if a.pairs:
        return pairs(a, wins, spans, offset)
    want = set(a.funcs.split(","))
    funcs = [(lo, hi, name) for lo, hi, name, _ in load_map(a.map)
             if (re.fullmatch(r"(?:hot\.)?(?:__imp__)?sub_([0-9A-F]{8})", name) or [0, 0])[1] in want]
    if not funcs:
        sys.exit("none of the functions in " + a.map)
    code, at = {}, {}
    for lo, hi, name in funcs:
        c = disassemble(a.nro, lo, hi)
        for i, (pc, mn, ops) in enumerate(c):
            at[pc] = (name, i)
        code[name] = c
    groups = collections.OrderedDict()
    for n, t0, t1 in spans if offset is not None else []:
        groups[n] = [w for w in wins if w["end"] + offset - w["len"] >= t0 - 0.5 and w["end"] + offset <= t1 + 10.5]
    groups["all"] = wins[a.from_report:]
    print(f"{len(wins)} reports of \"{a.thread}\", functions: " + ", ".join(f"{n} {hi - lo} bytes" for lo, hi, n in funcs))
    verdict = 0.0
    for g, ws in groups.items():
        if not ws:
            continue
        total = sum(w["total"] for w in ws)
        frame = sum(w["len"] for w in ws) * 1000.0 / sum(w["len"] * w["fps"] for w in ws)
        by = collections.Counter()
        kinds = collections.Counter()
        chain = 0
        for w in ws:
            for pc, n in w["pcs"].items():
                if pc not in at:
                    continue
                name, i = at[pc]
                c = code[name]
                k = kind(c[i][1])
                by[name] += n
                kinds[k] += n
                if k == "load" and chained(c, i):
                    chain += n
        inside = sum(by.values())
        ms = lambda n: n / total * frame
        loads = kinds["load"]
        print(f"== {g}: {len(ws)} reports, {total} samples of the thread ({sum(w['kernel'] * w['total'] for w in ws) / total * 100:.0f} % in the kernel), "
              f"frame {frame:.1f} ms")
        print(f"   in the functions {inside} samples = {inside / total * 100:.2f} % = {ms(inside):.2f} ± {ms(inside ** 0.5):.2f} ms a frame: "
              + ", ".join(f"{n} {ms(v):.2f}" for n, v in by.most_common()))
        print(f"   at loads {loads} = {ms(loads):.2f} ± {ms(loads ** 0.5):.2f} ms a frame ({loads / max(inside, 1) * 100:.0f} % of the functions' samples), "
              f"address from a load just before {chain} ({chain / max(loads, 1) * 100:.0f} % of them); "
              f"prefetches {kinds['prefetch']}, stores {kinds['store']}, other {kinds['other']}")
        if g != "all":
            verdict = max(verdict, ms(loads))
    if len(groups) == 1:
        verdict = ms(loads)
    print(f"verdict: {verdict:.2f} ms a frame at the loads of the slowest scene -> "
          + ("do (>= 0.60)" if verdict >= 0.6 else "do not (< 0.30)" if verdict < 0.3 else "border (0.30-0.60): only a cheap prefetch"))


if __name__ == "__main__":
    main()

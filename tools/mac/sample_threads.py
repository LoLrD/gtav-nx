import argparse
import collections
import re

THREAD = re.compile(r"^\s{4}(\d+) Thread_(\d+)(?:\s+DispatchQueue_\d+)?:?\s*(.*?)\s*$")
NODE = re.compile(r"^([\s+!:|]*?)(\d+) (.+?)\s+\(in ([^)]+)\)")


def parse(path):
    threads = {}
    name, stack = None, []
    graph = False
    for line in open(path, errors="replace"):
        if line.startswith("Call graph:"):
            graph = True
            continue
        if graph and line.startswith("Total number in stack"):
            break
        if not graph:
            continue
        m = THREAD.match(line)
        if m:
            name = (m.group(3) or "thread " + m.group(2)).split("  ")[0].strip()
            threads.setdefault(name, collections.Counter())
            stack = []
            continue
        m = NODE.match(line)
        if not m or name is None:
            continue
        depth, count, symbol = len(m.group(1)), int(m.group(2)), m.group(3).split(" + ")[0].strip()
        while stack and stack[-1][0] >= depth:
            d, c, s, kids = stack.pop()
            threads[name][s] += c - kids
            if stack:
                stack[-1][3] += c
        stack.append([depth, count, symbol, 0])
    while stack:
        d, c, s, kids = stack.pop()
        threads[name][s] += c - kids
        if stack:
            stack[-1][3] += c
    return threads


def short(symbol):
    m = re.search(r"n_([0-9A-F]{8})", symbol)
    if m:
        return "copy sub_" + m.group(1)
    return symbol[:70]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("sample")
    ap.add_argument("--threads", default="")
    ap.add_argument("--top", type=int, default=25)
    a = ap.parse_args()
    threads = parse(a.sample)
    wanted = [t.strip() for t in a.threads.split(",") if t.strip()]
    for name, counts in sorted(threads.items(), key=lambda kv: -sum(kv[1].values())):
        if wanted and not any(w in name for w in wanted):
            continue
        busy = {s: c for s, c in counts.items() if not re.search(r"__psynch|__semwait|__ulock|mach_msg|__workq|kevent|nanosleep|__wait4|cond_wait|swtch_pri|semaphore_wait|__select", s)}
        total = sum(counts.values())
        work = sum(busy.values())
        if not total:
            continue
        print(f"== {name}: {total} samples, {100 * work / total:.0f} % working")
        for s, c in sorted(busy.items(), key=lambda kv: -kv[1])[: a.top]:
            print(f"   {100 * c / max(1, work):5.1f}%  {short(s)}")


if __name__ == "__main__":
    main()

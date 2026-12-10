import datetime
import re
import sys

STAMP = r"\[(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d+)\]"
MARK = re.compile(STAMP + r".*\[bench\] MARK (\w+)")
REPORT = re.compile(STAMP + r".*\[renut\] ([\d.]+) s: (\d+) game frames .*?GPU ([\d.]+) ms a frame \((\d+) frames\)")


def seconds(stamp: str) -> float:
    return datetime.datetime.strptime(stamp, "%Y-%m-%d %H:%M:%S.%f").timestamp()


def main(path: str) -> None:
    marks: dict[str, float] = {}
    reports: list[tuple[float, float, int, float, int]] = []
    order: list[str] = []
    with open(path, errors="replace") as log:
        for line in log:
            if m := MARK.match(line):
                marks[m.group(2)] = seconds(m.group(1))
                if not m.group(2).endswith("_end"):
                    order.append(m.group(2))
            elif m := REPORT.match(line):
                reports.append((seconds(m.group(1)), float(m.group(2)), int(m.group(3)), float(m.group(4)), int(m.group(5))))
    print(f"{'window':<10} {'fps':>6} {'GPU ms':>7} {'reports':>8}")
    for name in order:
        start, end = marks[name], marks.get(f"{name}_end")
        if end is None:
            print(f"{name:<10} no end mark")
            continue
        inside = [r for r in reports if r[0] - r[1] >= start - 0.5 and r[0] <= end + 0.5]
        span = sum(r[1] for r in inside)
        frames = sum(r[2] for r in inside)
        gpu_frames = sum(r[4] for r in inside)
        gpu = sum(r[3] * r[4] for r in inside) / gpu_frames if gpu_frames else 0.0
        fps = frames / span if span else 0.0
        print(f"{name:<10} {fps:6.1f} {gpu:7.1f} {len(inside):8d}")


if __name__ == "__main__":
    main(sys.argv[1])

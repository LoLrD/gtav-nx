#!/usr/bin/env python3
import re
import statistics
import subprocess
import sys
import time

CLOSE = "__ZN3rex6memory22CloseFileMappingHandleElRKNSt3__14__fs10filesystem4pathE"
UNITS = {"B": 1 / 1048576, "K": 1 / 1024, "M": 1, "G": 1024, "T": 1048576}


def run(*args: str) -> str:
    return subprocess.run(args, capture_output=True, text=True, check=True).stdout


def sample() -> float:
    stat = run("vm_stat")
    page = int(re.search(r"page size of (\d+) bytes", stat)[1])
    pages = sum(int(re.search(rf"{name}:\s+(\d+)", stat)[1]) for name in ("Anonymous pages", "Pages stored in compressor"))
    owned = re.findall(r"^([\d.]+)([BKMGT])", run("top", "-l", "1", "-n", "10000", "-stats", "mem,command"), re.M)
    return pages * page / 1e6 - sum(float(size) * UNITS[unit] for size, unit in owned) * 1.048576


def without_owner() -> int:
    samples = [sample()]
    for _ in range(2):
        time.sleep(1)
        samples.append(sample())
    return round(statistics.median(samples))


def headroom() -> int:
    total, level = (int(run("sysctl", "-n", name)) for name in ("hw.memsize", "kern.memorystatus_level"))
    swapped = float(re.search(r"used = ([\d.,]+)M", run("sysctl", "-n", "vm.swapusage"))[1].replace(",", "."))
    return round(total / 1e6 * level / 100 - swapped)


def library(path: str) -> str | None:
    code = run("xcrun", "objdump", f"--disassemble-symbols={CLOSE}", path)
    if f"<{CLOSE}>:" not in code:
        return f"cannot tell whether {path} frees the game's memory: it has no CloseFileMappingHandle"
    stubs = re.findall(r"^0x([0-9a-f]+) \d+ _shm_unlink$", run("xcrun", "objdump", "--macho", "--indirect-symbols", path), re.M)
    if {int(stub, 16) for stub in stubs} & {int(target, 16) for target in re.findall(r"\tbl?\t0x([0-9a-f]+)", code)}:
        return f"{path} is from before 210cad92: every run would leave the game's memory taken until a restart; build it again"
    return None


if __name__ == "__main__":
    if sys.argv[1] == "without_owner":
        print(without_owner())
    elif sys.argv[1] == "headroom":
        print(headroom())
    else:
        sys.exit(library(sys.argv[2]))

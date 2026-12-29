#!/usr/bin/env python3
from __future__ import annotations

import ctypes
import functools
import http.client
import json
import os
import select
import shutil
import signal
import socket
import subprocess
import sys
import time
import urllib.parse
from collections.abc import Iterable
from datetime import datetime
from pathlib import Path

STALL_SECONDS = float(os.environ.get("HEAVY_STALL_MIN", "15")) * 60
EVERY = 30
CPU_SHARE = 0.01
CONTAINER_CPU_SHARE = 0.5
GRACE = 10
LABEL_KEY = "gtav.heavy"


class RUsageInfoV2(ctypes.Structure):
    _fields_ = [("uuid", ctypes.c_uint8 * 16)] + [
        (name, ctypes.c_uint64)
        for name in (
            "user_time", "system_time", "pkg_idle_wkups", "interrupt_wkups", "pageins", "wired_size",
            "resident_size", "phys_footprint", "proc_start_abstime", "proc_exit_abstime",
            "child_user_time", "child_system_time", "child_pkg_idle_wkups", "child_interrupt_wkups",
            "child_pageins", "child_elapsed_abstime", "diskio_bytesread", "diskio_byteswritten",
        )
    ]


class TimebaseInfo(ctypes.Structure):
    _fields_ = [("numer", ctypes.c_uint32), ("denom", ctypes.c_uint32)]


class DockerConnection(http.client.HTTPConnection):
    def __init__(self, path: str) -> None:
        super().__init__("localhost", timeout=30)
        self.unix_path = path

    def connect(self) -> None:
        self.sock = socket.socket(socket.AF_UNIX)
        self.sock.settimeout(self.timeout)
        self.sock.connect(self.unix_path)


LIBC = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
TIMEBASE = TimebaseInfo()
LIBC.mach_timebase_info(ctypes.byref(TIMEBASE))
TICK_SECONDS = TIMEBASE.numer / TIMEBASE.denom / 1e9
CHILDREN = (ctypes.c_int * 4096)()


class Asked(Exception):
    pass


def run(args: list[str]) -> str:
    try:
        return subprocess.run(args, capture_output=True, text=True, errors="replace", timeout=30).stdout
    except subprocess.TimeoutExpired:
        return ""


@functools.cache
def docker_socket() -> str | None:
    host = os.environ.get("DOCKER_HOST", "")
    if not host and shutil.which("docker"):
        host = run(["docker", "context", "inspect", "--format", "{{.Endpoints.docker.Host}}"]).strip()
    return host[len("unix://"):] if host.startswith("unix://") else None


def docker(method: str, path: str) -> object | None:
    connection = DockerConnection(docker_socket())
    try:
        connection.request(method, path)
        response = connection.getresponse()
        body = response.read()
    except (OSError, http.client.HTTPException):
        return None
    finally:
        connection.close()
    if response.status != 200:
        return None
    return json.loads(body)


def containers(job: str, pids: Iterable[int]) -> list[dict]:
    if docker_socket() is None:
        return []
    query = urllib.parse.quote(json.dumps({"label": [LABEL_KEY]}))
    owners = set(map(str, pids))
    found = []
    for box in docker("GET", f"/containers/json?filters={query}") or []:
        name = box["Labels"][LABEL_KEY]
        if name == job or name.rpartition("-")[2] in owners:
            found.append(box)
    return found


def container_cpu(cid: str) -> float | None:
    stats = docker("GET", f"/containers/{cid}/stats?stream=false&one-shot=true")
    if stats is None:
        return None
    return stats["cpu_stats"]["cpu_usage"]["total_usage"] / 1e9


def usage(pid: int) -> tuple[int, float] | None:
    info = RUsageInfoV2()
    if LIBC.proc_pid_rusage(pid, 2, ctypes.byref(info)) != 0:
        return None
    ticks = info.user_time + info.system_time + info.child_user_time + info.child_system_time
    return info.proc_start_abstime, ticks * TICK_SECONDS


def owner_pid(lock: Path) -> int | None:
    try:
        text = (lock / "owner").read_text()
    except FileNotFoundError:
        return None
    for line in text.splitlines():
        if line.startswith("pid "):
            return int(line[4:])
    return None


def started(pid: int) -> int | None:
    sample = usage(pid)
    return sample[0] if sample else None


def in_session(pid: int, session: int) -> bool:
    try:
        return os.getsid(pid) == session
    except ProcessLookupError:
        return False


def refresh(members: dict[int, int], root: int, session: int) -> None:
    todo = [pid for pid, start in members.items() if started(pid) == start and (pid == root or in_session(pid, session))]
    found: dict[int, int] = {}
    while todo:
        pid = todo.pop()
        start = started(pid)
        if pid in found or start is None:
            continue
        found[pid] = start
        count = LIBC.proc_listchildpids(pid, CHILDREN, ctypes.sizeof(CHILDREN))
        todo.extend(CHILDREN[:max(count, 0)])
    members.clear()
    members.update(found)


def cpu_by_key(pids: list[int], boxes: list[dict]) -> dict[str, float]:
    found = {}
    for pid in pids:
        sample = usage(pid)
        if sample is not None:
            found[f"{pid}/{sample[0]}"] = sample[1]
    for box in boxes:
        seconds = container_cpu(box["Id"])
        if seconds is not None:
            found[box["Id"]] = seconds
    return found


def written_files(pids: list[int]) -> dict[str, tuple[int, int]]:
    paths, mode, kind = set(), "", ""
    for line in run(["lsof", "-nP", "-w", "-a", "-p", ",".join(map(str, pids)), "-F", "atn"]).splitlines():
        tag, value = line[:1], line[1:]
        if tag == "f":
            mode, kind = "", ""
        elif tag == "a":
            mode = value
        elif tag == "t":
            kind = value
        elif tag == "n" and kind == "REG" and mode in ("w", "u"):
            paths.add(value)
    found = {}
    for path in paths:
        try:
            stat = os.stat(path)
        except OSError:
            continue
        found[path] = (stat.st_size, stat.st_mtime_ns)
    return found


def last_output(files: dict[str, tuple[int, int]]) -> list[str]:
    for path in sorted(files, key=lambda name: files[name][1], reverse=True):
        with open(path, "rb") as handle:
            handle.seek(max(0, files[path][0] - 4096))
            tail = handle.read()
        if b"\0" in tail:
            continue
        lines = tail.decode("utf-8", "replace").splitlines()[-10:]
        return [f"last output ({path}):"] + [f"  {line[:300]}" for line in lines]
    return ["last output: none"]


def report(label: str, root: int, lock: Path, idle: float, spent: float, pids: list[int], boxes: list[dict],
           files: dict[str, tuple[int, int]]) -> str:
    minutes = idle / 60
    lines = [
        f"== heavy watchdog {datetime.now():%m-%d %H:%M:%S}: stopping \"{label}\" (pid {root}, {lock.name}),"
        f" no progress for {minutes:.0f} min",
        f"cpu {spent:.2f} s in {minutes:.0f} min ({100 * spent / idle:.2f} % of one core), written files unchanged",
        "processes:",
    ]
    ps = run(["ps", "-o", "pid=,time=,command=", "-p", ",".join(map(str, pids))])
    lines += [f"  {line.strip()[:300]}" for line in ps.splitlines()[:40]]
    if boxes:
        lines.append("containers:")
        lines += [f"  {box['Id'][:12]} {box['Image']} {box['Command'][:200]}" for box in boxes]
    lines += last_output(files)
    return "\n".join(lines) + "\n"


def signal_pid(pid: int, number: int) -> None:
    try:
        os.kill(pid, number)
    except ProcessLookupError:
        pass


def stop(root: int, lock: Path, job: str, members: dict[int, int], session: int, spare_root: bool) -> list[int]:
    refresh(members, root, session)
    root_start = members.pop(root, None)
    if not spare_root:
        signal_pid(root, signal.SIGTERM)
    targets: dict[int, int] = {}
    deadline = time.monotonic() + GRACE
    while True:
        for pid in members.keys() - targets.keys():
            targets[pid] = members[pid]
            signal_pid(pid, signal.SIGTERM)
        boxes = containers(job, {root, *targets})
        for box in boxes:
            docker("POST", f"/containers/{box['Id']}/kill")
        alive = [pid for pid, start in targets.items() if started(pid) == start]
        if not alive and not boxes or time.monotonic() >= deadline:
            break
        time.sleep(0.2)
        refresh(members, root, session)
    for pid in alive:
        signal_pid(pid, signal.SIGKILL)
    if owner_pid(lock) == root:
        shutil.rmtree(lock, ignore_errors=True)
    while not spare_root and started(root) == root_start and time.monotonic() < deadline:
        time.sleep(0.2)
    if not spare_root and root_start is not None and started(root) == root_start:
        signal_pid(root, signal.SIGKILL)
        alive.append(root)
    return alive


def detach() -> None:
    if os.fork():
        os._exit(0)
    os.setsid()
    if os.fork():
        os._exit(0)
    print(os.getpid(), flush=True)
    null = os.open(os.devnull, os.O_RDWR)
    for stream in (0, 1, 2):
        os.dup2(null, stream)


def asked(*_: object) -> None:
    signal.signal(signal.SIGTERM, signal.SIG_IGN)
    raise Asked


def follow(events: select.kqueue, pid: int) -> bool:
    try:
        events.control([select.kevent(pid, select.KQ_FILTER_PROC, select.KQ_EV_ADD | select.KQ_EV_CLEAR,
                                      select.KQ_NOTE_EXIT | select.KQ_NOTE_FORK)], 0)
    except ProcessLookupError:
        return False
    return True


def watch(root: int, lock: Path, job: str, label: str, members: dict[int, int], session: int) -> bool:
    events = select.kqueue()
    if not follow(events, root):
        return True
    followed = set(members.items())
    previous: dict[str, float] = {}
    previous_files: dict[str, tuple[int, int]] = {}
    last = idle_since = time.monotonic()
    spent_idle = 0.0
    while True:
        seen = events.control(None, 64, 1.0)
        refresh(members, root, session)
        for pid, _ in members.items() - followed:
            follow(events, pid)
        followed = set(members.items())
        if any(event.ident == root and event.fflags & select.KQ_NOTE_EXIT for event in seen):
            return True
        if owner_pid(lock) != root:
            return False
        if STALL_SECONDS <= 0 or time.monotonic() - last < EVERY:
            time.sleep(0.05)
            continue
        pids = list(members)
        boxes = containers(job, pids)
        cpu = cpu_by_key(pids, boxes)
        files = written_files(pids)
        now = time.monotonic()
        grown = {key: max(0.0, seconds - previous.get(key, 0.0)) for key, seconds in cpu.items()}
        spent = sum(grown.values())
        in_boxes = sum(grown.get(box["Id"], 0.0) for box in boxes)
        if (spent - in_boxes > (now - last) * CPU_SHARE or in_boxes > (now - last) * CONTAINER_CPU_SHARE
                or files != previous_files):
            idle_since, spent_idle = now, 0.0
        else:
            spent_idle += spent
        previous, previous_files, last = cpu, files, now
        if now - idle_since >= STALL_SECONDS:
            break
    text = report(label, root, lock, now - idle_since, spent_idle, pids, boxes, files)
    (lock / "stall").write_text(text)
    with open(lock.parent / "heavy.stalls.log", "a") as log:
        log.write(text)
    alive = stop(root, lock, job, members, session, spare_root=False)
    if alive:
        with open(lock.parent / "heavy.stalls.log", "a") as log:
            log.write(f"killed after {GRACE} s: {' '.join(map(str, alive))}\n")
    return False


def main() -> None:
    root, lock, job, label = int(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
    session, members = os.getsid(root), {root: started(root)}
    detach()
    try:
        signal.signal(signal.SIGTERM, asked)
        over = watch(root, lock, job, label, members, session)
    except Asked:
        over = True
    if over:
        stop(root, lock, job, members, session, spare_root=True)


if __name__ == "__main__":
    main()

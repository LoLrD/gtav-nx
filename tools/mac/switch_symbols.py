#!/usr/bin/env python3
from __future__ import annotations

import json
import os
import re
import shlex
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path("/gtav-nx")
GENERATED = ROOT / "app/generated"
BASE = Path("/base")
FRESH = Path("/tmp/fresh")
BUILD = Path(os.environ["BUILD"])
JOBS = int(os.environ["JOBS"])
CHANGED = {str(ROOT / name) for name in os.environ["CHANGED"].split()}
GAME_CODE = (str(GENERATED), str(ROOT / "app/src/cpu/banjo_hot_"))
LIMIT = 200
LINKER_MADE = ("_DYNAMIC", "_GLOBAL_OFFSET_TABLE_")
TOOL = "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-"


def output(args: list[str], folder: Path = BUILD) -> str:
    return subprocess.run(args, cwd=folder, check=True, stdout=subprocess.PIPE, text=True, errors="replace").stdout


def link_tree(source: Path, target: Path, skip: tuple[str, ...]) -> None:
    for folder, names, files in os.walk(source):
        names[:] = [name for name in names if name not in skip]
        inside = target / Path(folder).relative_to(source)
        inside.mkdir(exist_ok=True)
        for name in files:
            if not name.endswith(skip) and not (inside / name).exists():
                (inside / name).symlink_to(Path(folder) / name)


def configure() -> None:
    link_tree(Path("/generated"), GENERATED, ("post_codegen.pch",))
    for name in re.findall(r"renut_\w+[.\w]*\.cpp", (GENERATED / "sources.cmake").read_text()):
        if not (GENERATED / name).exists():
            (GENERATED / name).touch()
    (BUILD / "CMakeFiles").mkdir(parents=True)
    shutil.copy(BASE / "CMakeCache.txt", BUILD)
    for path in (BASE / "CMakeFiles").glob("[0-9]*"):
        shutil.copytree(path, BUILD / "CMakeFiles" / path.name)
    done = subprocess.run(["cmake", "-S", ROOT / "app", "-B", BUILD], capture_output=True, text=True)
    if done.returncode:
        sys.exit(f"cmake failed:\n{done.stderr}")
    link_tree(BASE, BUILD, ("lto-cache", ".gch"))


def compile_commands(folder: Path) -> dict[str, tuple[str, list[str]]]:
    return {
        entry["output"]: (os.path.normpath(BUILD / entry["file"]), shlex.split(entry["command"]))
        for entry in json.loads(output(["ninja", "-t", "compdb"], folder))
        if entry["output"].endswith((".obj", ".o")) and " -c " in entry["command"]
    }


def dependencies() -> dict[str, set[str]]:
    found: dict[str, set[str]] = {}
    for line in output(["ninja", "-t", "deps"]).splitlines():
        if line.startswith("    "):
            current.add(os.path.normpath(BUILD / line.strip()))
        elif ": #deps" in line:
            current = found.setdefault(line.split(": #deps")[0], set())
    return found


def compile_object(command: list[str], out: Path) -> str:
    args, skip = [], False
    for arg in command:
        if skip:
            skip = False
        elif arg in ("-MF", "-MT", "-MQ", "-o"):
            skip = True
        elif arg not in ("-MD", "-MMD"):
            args.append(arg)
    done = subprocess.run([*args, "-o", out], cwd=BUILD, stderr=subprocess.PIPE, text=True, errors="replace")
    return done.stderr if done.returncode else ""


def link_inputs() -> tuple[list[str], list[str], set[str]]:
    lines = output(["ninja", "-t", "commands", "renut"]).splitlines()
    members = {}
    for line in lines:
        packed = re.search(r"gcc-ar qc (\S+) (.*?) && ", line)
        if packed:
            members[packed[1]] = packed[2].split()
    command = next(part for part in lines[-1].split(" && ") if " -o renut " in part)
    done = subprocess.run([*shlex.split(command), "-###"], cwd=BUILD, capture_output=True, text=True)
    args = shlex.split(next(line for line in done.stderr.splitlines() if "/collect2 " in line))
    folders = [arg[2:] for arg in args if arg.startswith("-L")]
    needed, offered, wraps, whole = [], [], set(), False
    for arg in args:
        name = arg.removeprefix(f"{BUILD}/")
        if arg in ("--whole-archive", "--no-whole-archive"):
            whole = arg == "--whole-archive"
        elif arg.startswith("--wrap="):
            wraps.add(arg.removeprefix("--wrap="))
        elif arg.startswith("-l"):
            offered.append(next(path for path in (f"{folder}/lib{arg[2:]}.a" for folder in folders) if os.path.exists(path)))
        elif name in members:
            (needed if whole else offered).extend(members[name])
        elif name.endswith((".obj", ".o")):
            needed.append(name)
        elif name.endswith(".a"):
            offered.append(name)
    return needed, [name for name in dict.fromkeys(offered) if name not in needed], wraps


def symbols(paths: list[str]) -> list[tuple[str, str, str]]:
    done = subprocess.run([f"{TOOL}gcc-nm", "-A", "-P", *paths], cwd=BUILD, check=True, capture_output=True, text=True)
    found = []
    for line in done.stdout.splitlines():
        where, _, rest = line.partition(": ")
        name, kind = rest.split(" ")[:2]
        found.append((where, name, kind))
    return found


def undefined(needed: list[str], offered: list[str], wraps: set[str], fresh: dict[str, str]) -> dict[str, list[str]]:
    paths = [fresh.get(name, name) for name in (*needed, *offered)]
    with ThreadPoolExecutor(JOBS) as pool:
        parts = list(pool.map(symbols, [paths[start:start + 50] for start in range(0, len(paths), 50)]))
    provider, wanted = {}, {}
    for where, name, kind in (row for part in parts for row in part):
        if kind == "U":
            wanted.setdefault(where, []).append(name)
        elif kind.isupper() or kind in "ui":
            provider.setdefault(name, where)
    for name in (*LINKER_MADE, *re.findall(r"(\w+)\s*=[^=]", (BUILD / "switch.ld").read_text())):
        provider.setdefault(name, "switch.ld")
    for name in wraps:
        provider.setdefault(f"__real_{name}", provider.get(name, "switch.ld"))
    sources = {path: name for name, path in fresh.items()}
    todo = [fresh.get(name, name) for name in needed]
    seen, missing = set(todo), {}
    while todo:
        where = todo.pop()
        for name in wanted.get(where, ()):
            if name not in provider and not name.startswith(("__start_", "__stop_")):
                missing.setdefault(name, []).append(sources.get(where, where))
            elif name in provider and provider[name] not in seen:
                seen.add(provider[name])
                todo.append(provider[name])
    return missing


def relative_incbins(commands: dict[str, tuple[str, list[str]]]) -> list[str]:
    return [
        source for source, command in commands.values()
        if "-flto" in command and "-fno-lto" not in command and not source.startswith(GAME_CODE)
        and re.search(rb'\.incbin\s+\\?"[^/]', Path(source).read_bytes())
    ]


def main() -> None:
    problems, fresh, later = [], {}, []
    if sys.argv[1:] != ["built"]:
        configure()
        before, commands, needs = compile_commands(BASE), compile_commands(BUILD), dependencies()
        stale = [name for name, (source, _) in commands.items()
                 if before.get(name) != commands[name] or CHANGED & (needs.get(name, set()) | {source})]
        later = [name for name in stale if commands[name][0].startswith(GAME_CODE)]
        if len(stale) - len(later) > LIMIT:
            print(f"{len(stale)} files changed, the quick check takes up to {LIMIT}: run \"switch_symbols.sh built\" before the link")
            return
        fresh = {name: str(FRESH / f"{index}.obj") for index, name in enumerate(stale) if name not in later}
        FRESH.mkdir()
        with ThreadPoolExecutor(JOBS) as pool:
            errors = dict(zip(fresh, pool.map(lambda name: compile_object(commands[name][1], fresh[name]), fresh)))
        for name, text in errors.items():
            if "No such file or directory" in text:
                later.append(name)
                del fresh[name]
            elif text:
                sys.exit(f"{commands[name][0]} does not compile:\n{text}")
        print(f"compiled {len(fresh)} changed files, left to the build: {len(later)}")
        for name in later:
            print(f"  {name}")
        problems += [f"relative .incbin under LTO: {source}" for source in relative_incbins(commands)]
    needed, offered, wraps = link_inputs()
    exists = lambda name: name in fresh or (BUILD / name).exists()
    missing = {
        name: wheres for name, wheres in
        undefined(list(filter(exists, needed)), list(filter(exists, offered)), wraps, fresh).items()
        if not set(wheres) <= set(later)
    }
    names = subprocess.run([f"{TOOL}c++filt"], input="\n".join(missing), capture_output=True, text=True).stdout.splitlines()
    problems += [f"undefined: {name}, needed by {', '.join(wheres[:3])}" for name, wheres in zip(names, missing.values())]
    print("\n".join(problems) or "symbols: all defined")
    sys.exit(bool(problems))


if __name__ == "__main__":
    main()

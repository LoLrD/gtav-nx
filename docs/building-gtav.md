# Building GTA V for the Switch

You build the game yourself, from your own copy. Nothing made from it ever leaves your computer: see
[Keeping it clean](../README.md#keeping-it-clean-rules-for-forks-and-downstream-releases).

One command does everything: it checks your files, builds the game and makes a folder for the SD card.

> [!NOTE]
> **Version 0.3.0 was built this way from start to finish on a Mac with Apple silicon**, from a fresh copy of the repository.
> We have not repeated that with 0.4.0 yet, and we have not tried a Windows or Linux PC. If a step fails, please
> [open an issue](https://github.com/LoLrD/gtav-nx/issues/new) with the last lines on your screen and your system. Do not
> attach game files or anything the build made.

## What you need

- Your own Xbox 360 GTA V: the **Install disc** (disc 1), the **Play disc** (disc 2) and **Title Update 27**
  (`tu00000009_00000000`, the last update the Xbox 360 got).
- A computer with Windows, Linux or macOS, **16 GB** of memory and about **60 GB** of free disk space (40 GB if your
  game is already unpacked).
- **Docker**, installed and running: [Docker Desktop](https://www.docker.com/products/docker-desktop/) on Windows and
  macOS ([OrbStack](https://orbstack.dev) works too on macOS), [Docker Engine](https://docs.docker.com/engine/install/)
  on Linux.
- A Switch with Atmosphère and the Homebrew Menu, and about 18 GB free on its SD card.

## Your game files

Put them in one folder, any name, anywhere. Either of these works:

- **The discs as they are**: two disc images (`.iso`) and the title update file. The names do not matter, the script
  looks inside.
- **The game already unpacked**: the folders `game`, `update` and `user`
  ([how they look](#the-game-folder-by-hand)).

## Build

1. Get this repository: `git clone https://github.com/LoLrD/gtav-nx.git`, or Code > Download ZIP on its page and unpack it.
2. Open a terminal in its folder, the one with `build.sh` and `build.ps1` in it. On Windows: open the folder in File
   Explorer, click the address bar, type `powershell` and press Enter.
3. Run one command with the path to your game files.

Windows (PowerShell):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 "D:\my game files"
```

Linux and macOS:

```bash
./build.sh "/path/to/my game files"
```

That is all. The script:

1. checks Docker, your files and the free space, and says in plain words what is wrong;
2. prepares the build tools (once);
3. builds the game and shows how far it is and about how long is left;
4. packs the game's archives so that they load faster on the Switch.

By our estimate the first build takes about 5 hours on a Mac with an M4 chip, longer on a slower computer: version 0.4.0
added about an hour to the translation of the game's code and almost two to the shader cache. You can stop it with Ctrl+C
or turn the computer off: the same command goes on from where it stopped.

When it says "Ready", the folder for the SD card is `out/sd/switch`. To put it on another disk, write a second folder after
the first one: `./build.sh "/path/to/my game files" "/path/to/another disk"`.

### After an update of this repository

`git pull` (or download the ZIP again and unpack it), then the same command again. It redoes only what changed. A new
version often brings a new profile of which code the game runs most; then the whole Switch program is built again, about an
hour. The step from 0.3.0 to 0.4.0 changes nearly everything, so count on the time of a first build. Copy the three files
from `out/sd/switch/gtav-nx/` to the SD card again, **all together**; the `data` folder stays as it is.

If you built version 0.2.0 with the two `docker` commands of its guide, the one command starts afresh and does not use what
they left. Delete `app/out`, `app/generated` and `out/docker` in the repository's folder to get about 6 GB back.

### Free the disk space again

What the build keeps for the next time (about 8 GB, or 23 GB when it unpacked your discs) is inside Docker. If you do
not plan to build again:

```bash
docker volume rm gtav-nx-work
```

```bash
docker image rm gtav-nx-build
```

## Install

Copy the folder `out/sd/switch` to the root of the SD card. It holds:

```
switch/gtav-nx/gtav-nx.nro          the game's program
switch/gtav-nx/deko3d_shaders.bin   its shader cache, about 640 MB
switch/gtav-nx/deko3d_shaders.bin.idx   the list of what is in the cache
switch/gtav-nx/data/                your game files, packed for the Switch
```

Start it from the Homebrew Menu. Launch the Homebrew Menu by holding R while starting a game (title takeover), not
from the album: the album gives a homebrew far less memory. The game writes `gtav.toml` and `gtav_settings.ini` next
to the NRO on its first start.

**Update `gtav-nx.nro`, `deko3d_shaders.bin` and `deko3d_shaders.bin.idx` together.** With an older cache the console
compiles the missing shaders while you play, and the game stutters until it has them. Without the `.idx` file of the same
build the first start reads the whole cache and takes longer.

## The HOME menu icon (recommended)

Started from an icon of its own on the HOME menu, the game also gets the Switch's fourth CPU core (about 10 % faster).
The icon is a small NSP that starts the NRO above, so a new build only replaces the NRO and its cache. It needs your
own console's `prod.keys` (only two of its keys are read, and the file is never copied). After the build, from the
repository's folder (in PowerShell write `"${PWD}:/gtav-nx"` instead of `"$PWD:/gtav-nx"`):

```bash
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/folder/with/prod.keys:/keys:ro" gtav-nx-build forwarder
```

If you gave the build a second folder for the result, add `-v "/path/to/another disk:/gtav-nx/out"` to the command; the
icon is then in `sd/` there.

Install `out/sd/gtav-nx.nsp` with DBI or Sphaira (it needs sigpatches). Never share the NSP or the keys.

## Problems

The script names most problems itself. A few need more words:

- **"not enough memory for Docker"**: Docker on Windows and macOS gets only a part of the computer's memory.
  - macOS: Docker Desktop > Settings > Resources, set at least 8 GB (12 GB is better).
  - Windows: make a text file `.wslconfig` in your user folder (`C:\Users\you`) with the two lines below, run
    `wsl --shutdown` and start Docker Desktop again.

    ```
    [wsl2]
    memory=12GB
    ```
- **The computer freezes or slows to a crawl while building**: let the build do fewer things at once. Linux and macOS:
  `JOBS=2 ./build.sh "/path/to/my game files"`. PowerShell: `$env:JOBS = 2`, then the usual command.
- **A step failed**: the end of its log is on the screen, the whole log is in `out/logs/`. Run the command again; if it fails
  at the same place, [open an issue](https://github.com/LoLrD/gtav-nx/issues/new) with the last lines of that log.
- **"XEX patch signature hash doesn't match"** means the patch and executable do not match. For disc images, run the
  build again to refresh the cached pair. For an unpacked game, use `default.xex` from the Play disc (disc 2) and
  `disc002/default.xexp` from Title Update 27. Both discs' patches have the same size.
- **"is not GTA V's TU 27 image"** in a log: `default.xex` or `default.xexp` is not the right one.
- **The Switch shows "A game file is missing", "was not copied whole" or "not the update.rpf of Title Update 27"**: copy the
  file it names to the SD card again and eject the card before you take it out.

# By hand

The one command above does all of this for you. The steps are here for those who want to run them one by one.

## The game folder by hand

```
gtav-data/
  game/      the files of the Play disc: default.xex, common.rpf, xbox360a.rpf, xbox360b.rpf, audio_rel.rpf, sfx/, ...
             and default.xexp from Title Update 27
  update/    update.rpf from Title Update 27
  user/0000000000000000/545408A7/00000002/
             the Install disc's four folders: 545408A700000000/part0.rpf, 545408A700000001/part1.rpf,
             545408A700000002/part2.rpf, 545408A700000003/part3.rpf
```

- **game/**: extract the Play disc image (any Xbox 360 ISO tool, or `python3 tools/extract_iso.py "Play disc.iso" -o
  gtav-data/game`).
- **user/...**: extract the Install disc image the same way and copy its four `545408A70000000N` folders into
  `gtav-data/user/0000000000000000/545408A7/00000002/`.
- **Title Update 27**: extract the package (any Xbox 360 package tool, or `python3 tools/stfs_extract.py
  tu00000009_00000000 tu27`). Open `tu27/disc002/` for the Play disc, or `tu27/` if the files are at the root.
  Copy `default.xexp` into `gtav-data/game/` and `update.rpf` into `gtav-data/update/`.

`python3 tools/check_game_data.py gtav-data` checks the folder in a second: every file is there, `default.xexp` is the patch
for this `default.xex`, and `update.rpf` is the one from Title Update 27 (56,389,632 bytes), byte for byte. The game accepts
no other.

## Docker by hand

From the repository's folder:

```bash
docker build -t gtav-nx-build tools/docker
```

```bash
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/gtav-data:/data:ro" gtav-nx-build
```

In PowerShell write `"${PWD}:/gtav-nx"` instead of `"$PWD:/gtav-nx"`.

Unlike the one command, this builds inside the repository's folder. On Windows, keep the repository inside WSL for it (for
example `\\wsl$\Ubuntu\home\you\gtav-nx`): a Windows folder works but is several times slower.

| Step | What it does |
| --- | --- |
| tools | builds the code generator, the shader translator and the shader tools for your computer |
| codegen | translates the game's code into C++ (`app/generated/`) |
| shaders | takes the game's shaders from `common.rpf` and `update.rpf` and translates them for the Switch |
| nro | builds the Switch program with the repository's PGO profile |
| cache | compiles the shader variants the game will ask for (`deko3d_shaders.bin`), so the console does not compile them while you play |

The result is `out/sd/switch/gtav-nx/`: `gtav-nx.nro`, `deko3d_shaders.bin` and `deko3d_shaders.bin.idx`, without the game's files: copy
`gtav-data/game`, `update` and `user` to `sd:/switch/gtav-nx/data/` yourself, or the packed ones (below). Each step's log is
in `out/docker/logs/`. By default it runs one job for every 2.5 GB of Docker's memory; `docker run -e JOBS=2 ...` sets the
number.

## macOS with the project's scripts

For those who want to work on the port: these scripts also build a Mac version of the game to test with. To play on the
Switch you do not need them, the one command is meant for a Mac too. We use the scripts every day, but the order of the
steps below has not been tried on a fresh copy of the repository.

On a Mac with Apple silicon: the Xcode command line tools, [Homebrew](https://brew.sh) (`brew install cmake ninja
python git`; Python 3.14 or later) and Docker ([OrbStack](https://orbstack.dev) or Docker Desktop) for the Switch build. The
scripts build with 6 compiler jobs at most (`JOBS=6`) to keep the Mac out of swap. They keep their caches beside the
repository, in `../shader-cache` and `../codegen-cache`.

Once:

```bash
python3 -m venv out/venv && out/venv/bin/pip install xxhash numpy pillow capstone
tools/mac/build_glslang.sh
git clone https://github.com/KhronosGroup/SPIRV-Cross.git ../SPIRV-Cross && git -C ../SPIRV-Cross checkout d72d059
tools/mac/deko3d_build_tools.sh ../SPIRV-Cross
```

DXC 1.8.2407 for macOS: build it with `app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/build-macos.sh v1.8.2407`. It
makes a folder `outputs` where you run it. Put `outputs/dxc-macos-universal` as `dxc-bin/bin/arm64/dxc-macos` and
`outputs/libdxcompiler.dylib` in `dxc-bin/lib/arm64/` (both under `app/thirdparty/reblue-XenosRecomp/thirdparty/`).

The game: `mkdir -p app/assets && cp gtav-data/game/default.xex gtav-data/game/default.xexp app/assets/`.

Then, in this order (the first line tells the scripts that no other build of the port waits for its turn on this Mac):

```bash
export HEAVY_LOCK_HELD=1
tools/mac/build_host.sh
tools/mac/codegen.sh
clang -O2 -c app/src/gtav/xmem_lzx.c -Isdk/thirdparty/libmspack/libmspack/mspack -Iapp/src/gtav -o out/xmem_lzx.o
clang -O2 -c sdk/thirdparty/crypto/rijndael-alg-fst.c -Isdk/thirdparty/crypto -o out/aes.o
clang++ -O2 -std=c++20 tools/gtav_shader_dump.cpp out/xmem_lzx.o out/aes.o -Iapp/src/gtav \
  -Isdk/thirdparty/crypto -Isdk/thirdparty/xxHash -o out/gtav_shader_dump
mkdir -p out/renut_shader_dump
out/gtav_shader_dump out/renut_image.bin out/renut_shader_dump gtav-data/game/common.rpf gtav-data/update/update.rpf
tools/mac/build_app.sh
tools/mac/switch_shaders.sh
tools/gtav_shader_cache.sh
BUILD_DIR=$PWD/app/out/switch-lto CONFIGURE_ARGS="$(cat tools/mac/switch_release.args) -DBANJO_PGO=use" \
  tools/mac/build_switch.sh
```

| Step | What it does |
| --- | --- |
| `build_host.sh`, `codegen.sh` | the code generator and the generated C++ (`app/generated/`) |
| `gtav_shader_dump` | takes the game's 4081 shaders from `common.rpf` and `update.rpf` |
| `build_app.sh` | the last steps of the generated C++, the Mac version of the game, its shader translator and the renderer's own shaders for the Switch |
| `switch_shaders.sh` | translates them for the Switch (`app/out/renut_switch`) |
| `gtav_shader_cache.sh` | compiles the shader variants the game will ask for (`out/sd/switch/gtav-nx/deko3d_shaders.bin`) |
| `build_switch.sh` | the Switch program with the repository's PGO profile, in Docker |

The result is `app/out/switch-lto/renut.nro` (copy it to the SD card as `gtav-nx.nro`) and
`out/sd/switch/gtav-nx/deko3d_shaders.bin`. `tools/mac/build_forwarder.sh` makes the HOME menu icon.

After a `git pull`, run `tools/mac/deko3d_build_tools.sh ../SPIRV-Cross` again, then the lines from `tools/mac/build_app.sh`
on: they redo only what changed. If the pull changed `pgo-inplace/`, delete `app/out/switch-lto` first, because the build
does not notice a new profile by itself.

## Pack the archives by hand

The game streams models, textures, animations and the map from its archives while you play. The Xbox 360 packs them
with LZX, which costs the Switch a good part of a CPU core whenever a new area loads. Packed again with zstd they
unpack several times faster and take about 1.5 % more room. The one command does it for you; by hand,
run this once after the build (it reads the archive key from `out/renut_image.bin`; about a quarter of an hour on a
ten-core computer):

```bash
tools/gtav_repack.sh gtav-data gtav-data-zstd
```

It writes a copy of the game folder with every archive packed again, compares each new archive with the original
entry by entry, and leaves `gtav-data` as it was. `update/update.rpf` is copied as it is: the game checks that file
whole, and a changed byte anywhere in it makes the game drop the title update's data and stop while it loads. Copy
`gtav-data-zstd` to the SD card instead of `gtav-data`. If it is interrupted, the same command goes on with the archives
that are left. `JOBS=4 tools/gtav_repack.sh ...` uses fewer CPU cores. With Docker, mount an empty folder at `/out`:

```bash
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/gtav-data:/data:ro" -v "/path/to/empty folder:/out" gtav-nx-build repack
```

The packed folder is `gtav-data` inside it. Build from the original folder: `gtav_shader_dump` reads only LZX. The game
reads both kinds of archive, so a folder that was never packed keeps working.

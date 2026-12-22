# Building GTA V for the Switch

You build the NRO yourself, from your own copy of the game. Nothing made from the game ever leaves your computer: see
[Keeping it clean](../README.md#keeping-it-clean-rules-for-forks-and-downstream-releases).

There are two ways:

- **Docker** (section 2): one image, the same steps on Windows, Linux and macOS. **Not tested from start to finish
  yet**: if a step fails, please open an issue with the end of its log.
- **macOS with the project's scripts** (section 2a): how the project's own builds are made, tested on every release.

## What you need

- Your own Xbox 360 GTA V: the **Install disc** (disc 1), the **Play disc** (disc 2) and **Title Update 27**
  (`tu00000009_00000000`, the last update the Xbox 360 got).
- **Docker**: [Docker Desktop](https://www.docker.com/products/docker-desktop/) on Windows or macOS (on macOS,
  [OrbStack](https://orbstack.dev) works too), Docker Engine on Linux. On Windows, use Docker Desktop's WSL 2 back end
  and keep this repository inside WSL (for example `\\wsl$\Ubuntu\home\you\gtav-nx`): building from a Windows folder
  works but is several times slower.
- About **40 GB** of free disk space and **16 GB** of memory. The first build takes 1-3 hours, mostly the
  Switch link; later builds reuse what did not change.
- A Switch with Atmosphère and the Homebrew Menu, and about 16 GB free on its SD card.

## 1. The game folder

Make one folder (called `gtav-data` here) with this layout:

```
gtav-data/
  game/      the files of the Play disc: default.xex, common.rpf, xbox360a.rpf, xbox360b.rpf, audio_rel.rpf, sfx/, ...
             and default.xexp from Title Update 27
  update/    update.rpf from Title Update 27
  user/0000000000000000/545408A7/00000002/
             the Install disc's four folders: 545408A700000000/part0.rpf, 545408A700000001/part1.rpf,
             545408A700000002/part2.rpf, 545408A700000003/part3.rpf
```

How to fill it from your own copies:

- **game/**: extract the Play disc image (any Xbox 360 ISO tool, or `python3 tools/extract_iso.py "Play disc.iso" -o
  gtav-data/game`).
- **user/...**: extract the Install disc image the same way and copy its four `545408A70000000N` folders into
  `gtav-data/user/0000000000000000/545408A7/00000002/`.
- **Title Update 27**: extract the package (any Xbox 360 package tool, or `python3 tools/stfs_extract.py
  tu00000009_00000000 tu27`), then copy `default.xexp` into `gtav-data/game/` and `update.rpf` into `gtav-data/update/`.

`python3 tools/check_game_data.py gtav-data` checks the folder in a second: every file is there and `update.rpf` is the one
from Title Update 27 (56,389,632 bytes), byte for byte. The game accepts no other. The Docker build runs the same check first.

## 2. Build

From the repository's folder:

```bash
docker build -t gtav-nx-build tools/docker
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/gtav-data:/data:ro" gtav-nx-build
```

On Windows PowerShell, write the folders as `-v "${PWD}:/gtav-nx" -v "D:\gtav-data:/data:ro"`.

The image (the first command) is built once: it holds devkitPro, clang, DXC and SPIRV-Cross. The second command runs
every step and prints each as it finishes:

| Step | What it does |
| --- | --- |
| tools | builds the code generator, the shader translator and the shader tools for your computer |
| codegen | translates the game's code into C++ (`app/generated/`) |
| shaders | takes the game's shaders from `common.rpf` and `update.rpf` and translates them for the Switch |
| nro | builds the Switch program with the repository's PGO profile |
| cache | compiles the shader variants the game will ask for (`deko3d_shaders.bin`), so the console does not compile them while you play |

The result is `out/sd/switch/gtav-nx/`: `gtav-nx.nro` and `deko3d_shaders.bin`. Each step's log is in `out/docker/logs/`. A failed step prints the
end of its log. After `git pull`, run the second command again: it redoes only what changed.

`JOBS=4` (`docker run -e JOBS=4 ...`) uses fewer CPU cores and fewer post-codegen processes, for a computer with less than 16 GB
of memory.

## 2a. Build on macOS with the project's scripts

On a Mac with Apple silicon: the Xcode command line tools, [Homebrew](https://brew.sh) (`brew install cmake ninja
python git`) and Docker ([OrbStack](https://orbstack.dev) or Docker Desktop) for the Switch build. The scripts build
with 6 compiler jobs at most (`JOBS=6`) to keep the Mac out of swap.

Once:

```bash
python3 -m venv out/venv && out/venv/bin/pip install xxhash numpy pillow capstone
tools/mac/build_glslang.sh
git clone https://github.com/KhronosGroup/SPIRV-Cross.git ../SPIRV-Cross && git -C ../SPIRV-Cross checkout d72d059
tools/mac/deko3d_build_tools.sh ../SPIRV-Cross
```

DXC 1.8.2407 for macOS: build it with `app/thirdparty/reblue-XenosRecomp/thirdparty/dxc-bin/build-macos.sh v1.8.2407`,
then put `dxc-macos-universal` as `dxc-bin/bin/arm64/dxc-macos` and `libdxcompiler.dylib` in `dxc-bin/lib/arm64/` (both
under `app/thirdparty/reblue-XenosRecomp/thirdparty/`).

The game: `mkdir -p app/assets && cp gtav-data/game/default.xex gtav-data/game/default.xexp app/assets/`.

Then, in this order:

```bash
tools/mac/build_app.sh
clang -O2 -c app/src/gtav/xmem_lzx.c -Isdk/thirdparty/libmspack/libmspack/mspack -Iapp/src/gtav -o out/xmem_lzx.o
clang -O2 -c sdk/thirdparty/crypto/rijndael-alg-fst.c -Isdk/thirdparty/crypto -o out/aes.o
clang++ -O2 -std=c++20 tools/gtav_shader_dump.cpp out/xmem_lzx.o out/aes.o -Iapp/src/gtav \
  -Isdk/thirdparty/crypto -Isdk/thirdparty/xxHash -o out/gtav_shader_dump
mkdir -p out/renut_shader_dump
out/gtav_shader_dump out/renut_image.bin out/renut_shader_dump gtav-data/game/common.rpf gtav-data/update/update.rpf
tools/mac/switch_shaders.sh
tools/gtav_shader_cache.sh
BUILD_DIR=$PWD/app/out/switch-lto CONFIGURE_ARGS="$(cat tools/mac/switch_release.args) -DBANJO_PGO=use" \
  tools/mac/build_switch.sh
```

| Step | What it does |
| --- | --- |
| `build_app.sh` | the code generator, the generated C++ (`app/generated/`), the Mac version of the game, its shader translator and the renderer's own shaders for the Switch |
| `gtav_shader_dump` | takes the game's 4081 shaders from `common.rpf` and `update.rpf` |
| `switch_shaders.sh` | translates them for the Switch (`app/out/renut_switch`) |
| `gtav_shader_cache.sh` | compiles the shader variants the game will ask for (`out/sd/switch/gtav-nx/deko3d_shaders.bin`) |
| `build_switch.sh` | the Switch program with the repository's PGO profile, in Docker |

The result is `app/out/switch-lto/renut.nro` (copy it to the SD card as `gtav-nx.nro`) and
`out/sd/switch/gtav-nx/deko3d_shaders.bin`. A later build after `git pull` runs the same lines and redoes only what changed. `tools/mac/build_forwarder.sh` makes the HOME menu icon.

## 2b. Pack the archives with zstd (recommended)

The game streams models, textures, animations and the map from its archives while you play. The Xbox 360 packs them
with LZX, which costs the Switch a good part of a CPU core whenever a new area loads. Packed again with zstd they
unpack several times faster and take about 1.5 % more room. Run this once, after the build (it reads the archive key from
`out/renut_image.bin`; about a quarter of an hour on a ten-core computer):

```bash
tools/gtav_repack.sh gtav-data gtav-data-zstd
```

It writes a copy of the game folder with every archive packed again, compares each new archive with the original
entry by entry, and leaves `gtav-data` as it was. `update/update.rpf` is copied as it is: the game checks that file
whole, and a changed byte anywhere in it makes the game drop the title update's data and stop while it loads. Copy `gtav-data-zstd` to the SD card in section 3 instead of
`gtav-data`. `JOBS=4 tools/gtav_repack.sh ...` uses fewer CPU cores. With Docker, mount an empty folder at `/out`:

```bash
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/gtav-data:/data:ro" -v "/path/to/empty folder:/out" gtav-nx-build repack
```

The packed folder is `gtav-data` inside it. Build from the original folder: `gtav_shader_dump` reads only LZX. The game
reads both kinds of archive, so a folder that was never packed keeps working.

## 3. Install

Copy to the SD card:

```
sd:/switch/gtav-nx/gtav-nx.nro      the NRO you built
sd:/switch/gtav-nx/deko3d_shaders.bin   the shader cache you built with it
sd:/switch/gtav-nx/data/game/       gtav-data/game     (or gtav-data-zstd/game, section 2b)
sd:/switch/gtav-nx/data/update/     gtav-data/update   (or gtav-data-zstd/update)
sd:/switch/gtav-nx/data/user/       gtav-data/user     (or gtav-data-zstd/user)
```

Start it from the Homebrew Menu. Launch the Homebrew Menu by holding R while starting a game (title takeover), not
from the album: the album gives a homebrew far less memory. The game writes `gtav.toml` and `gtav_settings.ini` next
to the NRO on its first start.

**Update the NRO and `deko3d_shaders.bin` together.** The cache is made for its own NRO's shaders: with an older one
the console compiles the missing shader variants while you play, and the game stutters until it has them. The cache
covers the variants the game asks for in nearly all places; the few it misses are compiled on the console once and
added to the file.

### The HOME menu icon (recommended)

Started from an icon of its own on the HOME menu, the game also gets the Switch's fourth CPU core (about 10 % faster).
The icon is a small NSP that starts the NRO above, so a new build only replaces the NRO and its cache. It needs your own console's
`prod.keys` (only two of its keys are read, and the file is never copied):

```bash
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/folder/with/prod.keys:/keys:ro" gtav-nx-build forwarder
```

Install `out/sd/gtav-nx.nsp` with DBI or Sphaira (it needs sigpatches). Never share the NSP or the keys.

## Problems

- **"The game folder is not complete"**: the lines below it name what is missing or wrong in the folder given to `/data`; its
  layout is in step 1.
- **The Switch shows "A game file is missing", "was not copied whole" or "not the update.rpf of Title Update 27"**: copy the
  file it names to the SD card again and eject the card before you take it out.
- **"is not GTA V's TU 27 image"**: `game/default.xexp` is not Title Update 27.
- **The build stops with "Killed", "worker processes died" or the computer freezes**: not enough memory; run with
  `-e JOBS=4` or lower.

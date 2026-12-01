# gtav-nx: GTA V on the Nintendo Switch (homebrew)

Grand Theft Auto V (Xbox 360, Title Update 27) statically recompiled to ARM64 with
[ReXGlue](https://github.com/rexglue/rexglue-sdk) and drawn with a deko3d renderer, for the
original Nintendo Switch. No emulator. A Switch branch of
[gtav-recomp](https://github.com/andrewnakas/gtav-recomp).

> [!WARNING]
> **The port is not finished.** It boots, plays the prologue and the first mission, and free roam
> in Los Santos runs at 25-29 fps on stock clocks with 30% traffic and lower with full traffic. A
> few rendering problems remain. The goal is a stable 30 fps without overclocking.

**No game is included, ever.** Not in this repository, not in any release. You bring your own
Xbox 360 discs and title update; everything made from them (the recompiled code, the game files,
the translated shaders, the NRO) is made on your own computer and stays there.

> [!WARNING]
> **Forking, mirroring or publishing your own builds?** Read
> [Keeping it clean](#keeping-it-clean-rules-for-forks-and-downstream-releases) first. The
> recompiled game code, the game's shaders and anything else made from the discs are **Rockstar
> Games' copyrighted work**. They must never be in a repository, release, NRO, NSP, mirror or
> download link. This project's GPL license covers only our own code and cannot give anyone the
> right to share Rockstar's.

## Status

| Area | State |
| --- | --- |
| Boot, menus | Work |
| Gameplay | Prologue, the first mission and free roam in Los Santos |
| Rendering | deko3d renderer from the game's translated shaders, scene at 640x360 upscaled to 720p. Rain particles draw. The sky flickers outdoors. A flat strip of road sometimes covers the ground outdoors |
| Audio | Works, with sources quieter than -48 dB cut, raised 9 dB over the game's level with soft peak limiting |
| Saving | Fixed in code, not confirmed on the console |
| Memory | Stable around 1.9 GB of the 3.2 GB a homebrew gets |
| Settings | L+R+Minus opens the port's menu: resolution, sharpening, traffic and population, world detail |

## Performance

Handheld, stock clocks: CPU 1020 MHz on three cores, GPU 460.8 MHz, memory 1600 MHz. The port asks
Horizon for Nintendo's own handheld profile with these GPU and memory clocks (`0x92220007`) at
start; nothing is overclocked.

| Place | fps |
| --- | --- |
| Legion Square, standing | 30 |
| City drive on autopilot (`tools/console-test/bench_city.txt`), 30% traffic | 25-29 |
| Free roam, 100% traffic | 19-23 |

The city is CPU-bound: all three cores are busy, about 110 ms of CPU time per frame across them,
and close to half of it is waiting on memory (memory at 2333 MHz alone gives 12-21% more frames).
The GPU takes 28-31 ms of the 33 ms frame, which is the second limit. deko3d's Zcull and depth
compression are settings (`gtav_deko3d_zcull`, `gtav_deko3d_depth_compression`), off until they are
measured.

What brought it here, in short:

- generated code passes values, the stack pointer and v0-v13 in registers between functions, and
  splits D-form base and displacement so the compiler can pair loads;
- hand-written ARM64 versions of hot game functions (scene traversal and culling, occlusion tests,
  animation, the voice mixer and resampler, memcpy and memset), each checked against the
  recompiled original by a differential mode (`gtav_nr_check`);
- the draw capture compares and copies only the registers and constants the renderer reads, and
  XMA frames are decoded once and cached;
- PGO and LTO on the console build.

## Building

On macOS or Linux with CMake, Ninja, clang, Python 3 and Docker:

1. Fetch the SDK's third-party sources: `python3 tools/fetch_thirdparty.py`.
2. Put your own `default.xex` and `default.xexp` (Title Update 27) in `gtav/assets/`.
3. Build the code generator from `sdk/` and run it in `gtav/`:
   `../sdk/out/mac-arm64/rexglue --force codegen gtav_manifest.toml`.
4. Build the desktop version, which also builds the renderer's own shaders:
   `cmake -S gtav -B build/mac -G Ninja -DCMAKE_BUILD_TYPE=Release -DREXSDK_DIR=$PWD/sdk`, then
   `cmake --build build/mac`.
5. Build the NRO: `LTO=ON tools/build_nro.sh`. Without `LTO` a renderer change relinks in under a
   minute. A profile-guided build takes a profile from the console first: `PGO=GENERATE
   tools/build_nro.sh`, play about 15 minutes, `tools/console-test/pgo_fetch.sh`, then
   `PGO=USE LTO=ON tools/build_nro.sh`.
6. Build the deko3d shaders and pack them into one file. The compiler is uam with the scheduling fixes of
   [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) (devkitPro's uam
   pairs instructions for dual issue, and its Maxwell barriers race at block ends):
   `tools/switch/build_uam.sh` builds it in the build image, then
   `python3 tools/mac/shader_census.py`, then
   `UAM_RUN="docker run --rm -v $PWD:$PWD -w $PWD gtav-nx-build" python3 tools/switch/deko3d_shaders.py`
   and `python3 tools/switch/deko3d_pack.py`.
7. Copy `tools/console-test/credentials.env.example` to `credentials.env`, set the console's
   address, then run `tools/console-test/upload_data.sh` (your game files) and
   `tools/console-test/deploy.sh --dk` (the NRO, `gtav/gtav_switch.toml` and `dk.pack`).

`tools/console-test/bench.txt` is a script the game runs by itself (`gtav_bench_script`): it goes
to fixed spots, compares settings in an A/B sweep and quits. `bench_city.txt` drives the same
route through Los Santos on autopilot every time, for comparing builds.
`tools/console-test/collect.sh NAME` fetches the logs and prints the sweep as a table.

## Credits

- [gtav-recomp](https://github.com/andrewnakas/gtav-recomp) by Andrew Nakas: the recompilation and
  the renderer this port is built on.
- [ReXGlue](https://github.com/rexglue/rexglue-sdk) for the recompiler and SDK;
  [masseffect-nx](https://github.com/nebadasSwifty/masseffect-nx) for the Switch fork of the SDK,
  with the Horizon layer by StevensND (`sdk/UPSTREAM.md`).
- [plume](https://github.com/renderbag/plume) and
  [XenosRecomp](https://github.com/hedge-dev/XenosRecomp).

## Keeping it clean: rules for forks and downstream releases

This project only works because it **never distributes Rockstar Games' or Microsoft's work**, the
same way [gtav-recomp](https://github.com/andrewnakas/gtav-recomp) does. Every player recompiles
their own copy from their own discs. If you fork this repository, mirror it or share builds with
friends, the same rules apply to you.

### Never distribute any of these

| What | Why it is Rockstar's / Microsoft's |
|---|---|
| Disc images (ISO), extracted disc folders, `default.xex` / `default.xexp`, `.rpf` archives, install packages | the game itself |
| Title updates (`tu00000009_00000000`, `update.rpf`), or links to sites that host them | the game's executable and data |
| Extracted assets: models, textures, audio, maps, scripts, text | the game's data |
| **The generated C++** (`gtav/generated/`, the files the codegen writes) | a mechanical translation of the game's code is still the game's code |
| **The NRO or an NSP**, or any other binary with the game linked in | compiled game code |
| **Game shaders in any form**: the originals, HLSL, SPIR-V (`spirv/`), pipeline caches, `shader_cache` | translated game code |
| Your game folder on the SD card, saves, memory dumps, GPU captures, traces, and logs that contain game memory | game data |

### Rules for working on the code

- **Never use the leaked Rockstar source code**, not even for names, comments or structure. Work only
  from your own analysis of your own copy of the game.
- Don't commit anything game-derived, even temporarily. Git history is permanent, and a deleted
  file stays downloadable from old commits.
- Function addresses, sizes and hook names (the manifest, the codegen partition, the hook lists)
  are our own analysis and are fine. Code copied from the game is not, including code pasted from
  a disassembly or from the generated C++.

### Why this matters

- **The GPL can't help you here.** The GNU GPL covers *our* code, and you may share and modify that
  freely under its terms. It gives no rights to Rockstar's or Microsoft's work, because nobody here
  owns them. Sharing a build with the game inside is copyright infringement by whoever shares it,
  whatever license file sits next to it.
- **Recompiling isn't a clean room.** The output of the recompiler is the game's code in another
  form. It is legal for you to make it from a copy you own. It isn't legal to hand it to someone else.
- **One bad mirror can end the project for everyone.** A takedown aimed at a build with game content
  can take this repository with it.

If you find game content in this repository or in a fork that links here, please open an issue
(without attaching the content) so it can be removed.

## License and legal

This project is free software under the **GNU GPL, version 3 or later** (`LICENSE`). Bundled
third-party components keep their own licenses; they are listed in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

No Rockstar Games or Microsoft code, data, shaders or title-update files are in this repository,
and the project never used leaked source code. What you make from your own discs is for you alone:
don't share your game folder or your NRO. The GPL applies to this project's own code only; it
grants no rights to Rockstar Games' or Microsoft's work.

Grand Theft Auto V is a trademark of Take-Two Interactive Software. This project is not affiliated
with or endorsed by Rockstar Games, Take-Two Interactive, Microsoft or Nintendo.

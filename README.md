# gtav-nx: GTA V on the Nintendo Switch (homebrew)

Grand Theft Auto V (Xbox 360, Title Update 27) statically recompiled to ARM64 with
[ReXGlue](https://github.com/rexglue/rexglue-sdk) and drawn with the Renut renderer on deko3d, for the original
Nintendo Switch. No emulator. Built on [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).

> [!WARNING]
> **The project is not finished.** Version 0.2.0 holds 30 fps in calm scenes and while driving in the benchmark, but
> heavy moments (chases, explosions, dense traffic) still drop to about 20 fps, some rendering bugs remain, and the game
> can crash.

**No game is included, ever.** Not in this repository, not in any release, and there is no ready-made NRO. You bring
your own Xbox 360 discs and Title Update 27, and build the NRO on your own computer with one Docker command
([docs/building-gtav.md](docs/building-gtav.md)). Everything made from your discs stays with you.

> [!WARNING]
> **Forking, mirroring or sharing builds?** Read [Keeping it clean](#keeping-it-clean-rules-for-forks-and-downstream-releases)
> first. The recompiled game code, the game's shaders and anything else made from the discs are **Rockstar Games'
> copyrighted work** and must never be in a repository, release, NRO, NSP, mirror or download link.

## Status

| Area | State |
| --- | --- |
| Story, free roam, driving | Playable; not every mission has been checked |
| Picture | Works, rain and snow included; a few rendering problems remain |
| Sound, saving | Work |
| Menus | The game's own; the port's settings are rows in its pause menu |
| Buttons | Switch button icons in hints and menus, a Switch on the controls screen |
| Gyro | Aiming with motion while the game aims (ZL) |
| Online | Not available (the online tabs are hidden) |

## Settings

In the pause menu, under Settings. They are kept in `gtav_settings.ini` next to the NRO.

| Where | Row | What it does |
| --- | --- | --- |
| Graphics | Resolution | How sharp the 3D picture is. Handheld: 768x432, 896x504 (default), 1024x576, 1152x648 or 1280x720; the menus and the HUD at 720p. Docked: 896x504, 1152x648, 1280x720 (default), 1600x900 or 1920x1080; the menus and the HUD at 1080p. The row shows the current mode's choices and each mode keeps its own. Lower is faster. It changes after a restart. |
| Graphics | Density | How many people and cars are on the streets: 50% (default), 80% or 100% (as on the Xbox 360). Fewer is faster. |
| Graphics | FSR 1 | A sharper upscale of the 3D picture: Off, Lite (default) or Full. Full is sharper and costs a little more. |
| Graphics | Full draw distance | Draws far objects and shadows as far as the Xbox 360 does. Off by default: shorter is faster. |
| Graphics | World details | Full shadows, reflections and small props, as on the Xbox 360. Off by default: lighter is faster. |
| Controls | Gyro aiming, Gyro sensitivity | Aim by moving the console while the game aims (ZL). On by default. |
| Controls | Button layout | Nintendo (default): the buttons go by their letters, the Switch's A is the game's A. Xbox: they go by their places, as on an Xbox 360 controller. In both, A confirms and B goes back in the menus. It changes after a restart. |
| Display | Language | The game's language. The game starts in the console's language. |

**L + R + Minus** opens the port's own menu: the cheat menu and the achievements list. The cheat menu has the game's
cheat codes and a few more, refused during missions just as the game refuses its codes:

- **Teleport:** the heroes' houses (both of Franklin's), well-known places and the map marker; you arrive at the front
  door, facing it.
- **Character:** play as one of 75 other people (law and army, gangs, city people and special ones). The hero waits
  aside as he is, with his clothes and weapons, and comes back by itself before a mission, a save, an arrest or a
  death, or with "Back to the hero".

## Performance

Handheld, 896x504 (the default), 50% density, FSR 1 Lite, stock clocks (no overclock), archives packed with zstd,
started from the HOME menu icon, measured with the port's benchmark script (fixed places and a fixed drive). The 1% low
is the frame rate of the slowest 1% of frames.

| Place | Median fps | 1% low |
| --- | --- | --- |
| Legion Square, standing | 30 | 27 |
| Open country | 30 | 27 |
| A street at night | 30 | 26 |
| Driving through Los Santos | 30 | 24 |

That is the benchmark. In real play the calm scenes hold 30, while heavy moments (chases, explosions, dense traffic)
still drop to about 20 fps. While driving, the GPU is now close to its limit too.

Started from its own HOME menu icon, the game gets the Switch's fourth CPU core. How to make the icon is in
[docs/building-gtav.md](docs/building-gtav.md#the-home-menu-icon-recommended).

## Known problems

- Heavy moments (chases, explosions, dense traffic) drop to about 20 fps.
- Some rendering bugs remain, and the game can crash.
- Not every mission has been played through.

## Building and installing

The short version, with Docker installed (Windows, Linux or macOS; this way is not tested from start to finish yet,
the guide also has the macOS way the project's own builds use):

```bash
docker build -t gtav-nx-build tools/docker
docker run --rm -v "$PWD:/gtav-nx" -v "/path/to/your/gtav-data:/data:ro" gtav-nx-build
```

Then copy `out/sd/switch/gtav-nx/` (the NRO and its shader cache, `deko3d_shaders.bin`) and your game folder to the SD
card. When you update, replace both files together. Recommended: pack the game's archives with zstd first (they load
several times faster and take about 1.5% more room; `update.rpf` stays as it is); how, in section 2b of the guide. The whole guide, with how to make the game folder from your
discs: [docs/building-gtav.md](docs/building-gtav.md).

## Bringing a save from the PC or the old port

To go on with a Story Mode save from the PC version or from an older PC-based Switch port, use the
[save converter](https://quatr3ll.github.io/gtav-nx-save-converter/) by quatr3ll
([source](https://github.com/quatr3ll/gtav-nx-save-converter)). It works in the browser on your own computer. Back up
your profile folder on the SD card first. It is a separate project: please report its problems on its own page.

## Credits

- [gtav-recomp](https://github.com/andrewnakas/gtav-recomp) by Andrew Nakas: the recompilation this port started from.
- [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) and
  [katamari-nx](https://github.com/ChanseyIsTheBest/katamari-nx): the base this port is built on, with the fixes and
  optimisations of the other Switch ports of Xbox 360 games. Its own documentation is in [docs/](docs/).
- [reNut](https://github.com/masterspike52/reNut): the Direct3D-level renderer.
- [ReXGlue](https://github.com/rexglue/rexglue-sdk): the recompiler and SDK.
- [plume](https://github.com/renderbag/plume), [XenosRecomp](https://github.com/hedge-dev/XenosRecomp),
  [devkitPro](https://devkitpro.org) and deko3d.

## Keeping it clean: rules for forks and downstream releases

This project only works because it **never distributes Rockstar Games' or Microsoft's work**. Every player builds
their own copy from their own discs. If you fork this repository, mirror it or share builds with friends, the same
rules apply to you.

### Never distribute any of these

| What | Why it is Rockstar's or Microsoft's |
| --- | --- |
| Disc images (ISO), extracted disc folders, `default.xex` / `default.xexp`, `.rpf` archives, install packages | the game itself |
| Title updates (`tu00000009_00000000`, `update.rpf`), or links to sites that host them | the game's executable and data |
| Extracted assets: models, textures, audio, maps, scripts, text | the game's data |
| **The generated C++** (`app/generated/`, the files the code generator writes) | a mechanical translation of the game's code is still the game's code |
| **The NRO or an NSP**, or any other binary with the game linked in | compiled game code |
| **Game shaders in any form**: the originals, HLSL, SPIR-V, GLSL, DKSH, shader packages and caches | translated game code |
| Your game folder on the SD card, saves, memory dumps, GPU captures and logs that contain game memory | game data |

### Rules for working on the code

- **Never use the leaked Rockstar source code**, not even for names, comments or structure. Work only from your own
  analysis of your own copy of the game.
- Don't commit anything game-derived, even for a moment. Git history is permanent, and a deleted file stays
  downloadable from old commits.
- Function addresses, sizes and hook names are your own analysis and are fine. Code copied from the game is not,
  including code pasted from a disassembly or from the generated C++.

### Why this matters

- **The GPL can't help you here.** The GNU GPL covers *our* code. It gives no rights to Rockstar's or Microsoft's
  work, because nobody here owns it. Sharing a build with the game inside is copyright infringement by whoever shares
  it, whatever license file sits next to it.
- **Recompiling isn't a clean room.** The recompiler's output is the game's code in another form. You may make it from
  a copy you own; you may not hand it to someone else.
- **One bad mirror can end the project for everyone.** A takedown aimed at a build with game content can take this
  repository with it.

If you find game content in this repository or in a fork that links here, please open an issue (without attaching the
content) so it can be removed.

## License and legal

This project is free software under the **GNU GPL, version 3 or later** (`LICENSE`). Bundled third-party components
keep their own licenses: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

No Rockstar Games or Microsoft code, data, shaders or title-update files are in this repository, and the project never
used leaked source code. What you make from your own discs is for you alone: don't share your game folder or your
NRO.

Grand Theft Auto V is a trademark of Take-Two Interactive Software. This project is not affiliated with or endorsed by
Rockstar Games, Take-Two Interactive, Microsoft or Nintendo.

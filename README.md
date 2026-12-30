# gtav-nx: GTA V on the Nintendo Switch (homebrew)

Grand Theft Auto V (Xbox 360, Title Update 27) statically recompiled to ARM64 with
[ReXGlue](https://github.com/rexglue/rexglue-sdk) and drawn with the Renut renderer on deko3d, for the original
Nintendo Switch. No emulator. Built on [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base).

> [!WARNING]
> **The project is not finished.** The city, driving and most fights hold about 30 fps, but big explosions and crowds drop
> to 22–27. Some rendering bugs may remain, and the game can crash.

**No game is included, ever.** Not in this repository, not in any release, and there is no ready-made NRO. You bring
your own Xbox 360 discs and Title Update 27, and build the NRO on your own computer with one command
([docs/building-gtav.md](docs/building-gtav.md)). Everything made from your discs stays with you.

> [!WARNING]
> **Forking, mirroring or sharing builds?** Read [Keeping it clean](#keeping-it-clean-rules-for-forks-and-downstream-releases)
> first. The recompiled game code, the game's shaders and anything else made from the discs are **Rockstar Games'
> copyrighted work** and must never be in a repository, release, NRO, NSP, mirror or download link.

## Status

| Area | State |
| --- | --- |
| Story, free roam, driving | Playable; not every mission has been checked |
| Picture | Works, rain and snow included; some rendering problems may remain |
| Sound, saving | Work |
| BAWSAQ | Open without Rockstar's servers: prices follow the date and time in the game, and the game's own rules for the missions that move shares apply. Other players' trades do not move them |
| Menus | The game's own; the port's settings are rows in its pause menu |
| Buttons | Switch button icons in hints and menus, a Switch on the controls screen; Nintendo or Xbox layout |
| Gyro, rumble | Aiming with motion while the game aims (ZL); HD rumble |
| Phone photos | Saved from the phone's camera as ordinary JPEG files to the `photos` folder next to the NRO, up to 96; seen and deleted in the pause menu's Gallery. The `.json` beside each one belongs to it: without it the gallery skips the photo. Sharing is not available |
| Multiplayer | Experimental: play with friends by a room code. The consoles connect straight to each other, not to Rockstar's servers. Public servers (Cloudflare, Google, Mosquitto and EMQX) only help them find each other. Those servers and your friends see your IP address, so give the code to friends only; nothing is sent before you invite a friend or join by a code. Everyone needs the same version of the port. Not tried between two consoles yet |

## Settings

In the pause menu, under Settings. The port's own rows are kept in `gtav_settings.ini` next to the NRO. They work at
once, except the two marked "after restart".

| Where | Row | What it does |
| --- | --- | --- |
| Graphics | Resolution (after restart) | How sharp the 3D picture is. Lower is faster. Handheld: 768x432, 896x504 (default), 1024x576, 1152x648 or 1280x720. Docked: 896x504, 1152x648, 1280x720 (default), 1600x900 or 1920x1080. The row shows the choices for how you play now, and each way keeps its own. The menus and the HUD are always sharp: 720p handheld, 1080p docked. |
| Graphics | Density | How many people and cars are on the streets: 50% (default), 80% or 100% (as on the Xbox 360). Fewer is faster. At 50% there are also no passing trains, boats and garbage trucks. |
| Graphics | Upscaling | How the 3D picture is stretched to the screen: Off (the softest), FSR Lite, FSR Full, MAKO (default) or FSR 3.1. MAKO is sharp and costs about the same as FSR Lite; FSR Full costs a little more. FSR 3.1 builds the picture from several frames and smooths the edges itself, so the row below does nothing while it is on; it is by far the heaviest. |
| Graphics | Anti-aliasing | Smooths jagged edges: Off (the sharpest and fastest), FXAA (the game's own, as on the Xbox 360, the softest), SMAA (default), CMAA2 or TAA. SMAA keeps the picture sharper than FXAA and costs a little more. CMAA2 draws slightly smoother edges. TAA also uses the frames before, so wires and leaves shimmer less, but fast things can look smeared. |
| Graphics | Full draw distance | Draws far objects as far as the Xbox 360 does. Off by default, because it costs 2 to 3 fps in the city and in fights. While it is off, things in the distance change to simpler models sooner than on the Xbox 360. Cutscenes, sniper scopes, zoomed cameras and missions that ask for more get the full distance either way. The sun's shadows reach as far as on the Xbox 360 either way. |
| Graphics | World details | Full shadows and reflections, as on the Xbox 360. Off by default: lighter is faster. |
| Graphics | Frame generation | Off (default), Performance or Quality. Both add made-up frames when the game does not reach the frame limit below; Quality draws the movement in them more carefully and takes more of the GPU: in a calm scene on the console the game still drew about 29 frames a second of its own with it. Fast movement shows artifacts in both. The game itself then runs at up to 30, and the made-up frames fill the rest. It needs files you make yourself, see below; without them the row goes back to Off and a message says so. |
| Graphics | Frame limit | How many frames a second are shown: 30 (default), as on the Xbox 360, or 60. Without frame generation 60 is meant for an overclocked console: at stock clocks there is seldom room for more than 30. We checked it only in the Mac build, not on a console yet. |
| Controls | Rumble strength | From none to full (default). It takes the place of the game's Vibration switch. |
| Controls | Gyro aiming, Gyro sensitivity | Aim by moving the console while the game aims (ZL). On by default. |
| Controls | Button layout (after restart) | Nintendo (default): the buttons go by their letters, so the Switch's A is the game's A. Xbox (Switch menus): by their places in gameplay, as on an Xbox 360 controller, while A confirms and B goes back in the menus and phone. Xbox: by their places everywhere, including the menus and phone (B confirms, A goes back). |
| Display | HUD size, Subtitle size | Normal (default), Large or Extra Large. HUD size changes the radar, the feed, the help text, the wanted stars, ammo and cash, the street and vehicle names, the phone, the character wheel, the button prompts and the menus of the shops and the wardrobe. It is the same in handheld mode and on the TV. The subtitles have their own size. |
| Display | Units of measurement | By game language (default): miles, feet and mph in English, kilometers, meters and km/h in every other language, as on the Xbox 360. Kilometers or Miles sets them in any language: in the statistics, on the map and the radar, in stunt jumps, golf and the other activities. |
| Extras | Chop's training | Off (default): as in the game. On: happy, knows every trick and finds weapons and health packs, as if raised in the iFruit app, which is gone. Taken between missions; if Chop is already beside you, at your next visit. |
| Extras | Own number plate, Plate style | Up to 8 characters of A-Z, 0-9 and spaces, typed on the console's keyboard; empty puts the game's own plates back. It is on Michael's, Franklin's and Trevor's own cars, and at Los Santos Customs for any other. Taken between missions. |
| Display | Language | The game's language. The first start takes the console's language; after that the game keeps your choice. |

**Frame generation** comes from the PC program Lossless Scaling, and no part of it is included. You need your own copy
and the shader files made from its `Lossless.dll`. If you already have them in `config/lsfg/Cache/Deko3D` on the SD card
for another Switch port, there is nothing to do. To make them, install [Node.js](https://nodejs.org), download
[lsfgprep-bundle.js](https://github.com/lemasterxar5/blacklight_reswitch/blob/main/installer/wasm/lsfgprep-bundle.js) from
Blacklight ReSwitch, and run this in the repository's folder:

```bash
node tools/lsfg_prepare.mjs lsfgprep-bundle.js "/path/to/Lossless.dll" lsfg
```

Copy the two folders it makes in `lsfg`, `Performance` and `Quality`, to `config/lsfg/Cache/Deko3D` on the SD card.
Without them the game runs as usual. Frame generation looks best where the game holds 30, and the buttons answer a little
later. It rests while the pause menu is open and on loading screens. The fps overlay of Status Monitor counts the made-up
frames too.

**L + R + Minus** opens the port's own menu: the cheat menu, the achievements list and, when the `scripts` folder has
mods in it, the [Lua mods](docs/scripting.md), one line each: Left or Right turns a mod on or off, the confirm button
opens its menu. The cheat menu is in English, Russian or Simplified Chinese, by the game's language:

- **Left and Right** change a row at once: invincibility, the weather (it stays until you pick "The game's"), the time in
  steps of three hours, never wanted, infinite ammo. **A** does the row or opens its list, **B** goes back.
- **Vehicles, places and characters** are lists: Left and Right jump between their groups, and the cursor waits on the
  last one you took. **Go to the marker** needs a marker on the pause map.
- **Character:** play as one of 75 other people. The hero waits aside as he is, with his clothes and weapons, and comes
  back by himself before a mission, a save, an arrest or a death, or with **X**.
- **The rest:** money, repairs, stopping the clock and the game's other cheat codes, each with its real state.
- **Turn everything off** takes off all that is on and brings back the weather, the clock and the hero. The hour, the
  money, the weapons and the achievements stay as they are.

The rows show what the game has right now. When the game would refuse a cheat, on a mission for example, the row says
"Not allowed" and the reason is under the list.

**Ready mods:** [mods.zip](https://github.com/LoLrD/gtav-nx/releases/download/v0.4.0/mods.zip) has six: a speedometer, a
first person view, bodyguards, tougher police, zombies and chaos. Unpack it into `sd:/switch/gtav-nx`. All six are off until
you turn them on in this menu. If you already have a `scripts` folder, copy only the mods you want: `mods.ini` in the
archive would replace yours.

**Achievements:** the game stops giving them after one of its own cheat codes, until you restart it. In this menu those
are "Weapons and ammo", the vehicles "by game code" and the codes under "The rest", and each says so before you press.
The other rows do not turn achievements off.

## Performance

With the default limit of 30, the city, driving and most fights hold about 30 fps. Big explosions and crowds drop to 22–27.

To compare the versions, both went the same route with the limit taken off: handheld, everything at its defaults (896x504,
50% density, MAKO, SMAA, no frame generation), stock clocks (no overclock), started from the HOME menu icon. One run of
each, average fps:

| Place | 0.3.0 | 0.4.0 |
| --- | --- | --- |
| Legion Square, standing | 39 | 43 |
| Fast driving through the city | 32 | 36 |
| A shootout with the police | 30 | 33 |
| Rockets and explosions on the pier | 24 | 27 |

Full draw distance takes 2 to 3 fps off the driving and the shootout.

Started from its own HOME menu icon, the game gets the Switch's fourth CPU core. How to make the icon is in
[docs/building-gtav.md](docs/building-gtav.md#the-home-menu-icon-recommended).

## Known problems

- Big explosions and crowds drop to 22–27 fps.
- Fast movement shows artifacts with frame generation.
- Some rendering bugs may remain, and the game can crash.
- Not every mission has been played through.

## Building and installing

You need your own Xbox 360 discs of GTA V, Title Update 27 and [Docker](https://docs.docker.com/get-started/get-docker/).
Put the two disc images and the update in one folder and run one command.

Windows (PowerShell):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1 "D:\my game files"
```

Linux and macOS:

```bash
./build.sh "/path/to/my game files"
```

It checks your files, builds the game and makes the folder `out/sd/switch`: copy it to the root of your SD card. If it
stops, the same command goes on from where it was. By our estimate the first build takes about 5 hours on a Mac with an M4
chip and longer on a slower computer; about two of them go to the shader cache.

We built version 0.3.0 this way from start to finish on a Mac with Apple silicon. We have not repeated that with 0.4.0 yet,
and we have not tried a Windows or Linux PC. If a step fails, please
[open an issue](https://github.com/LoLrD/gtav-nx/issues/new) with the last lines on your screen.

**Updating:** build again and replace all three files next to each other on the SD card: `gtav-nx.nro`,
`deko3d_shaders.bin` and `deko3d_shaders.bin.idx`. The shader cache is about 640 MB now, 120 MB in 0.3.0. Your game files,
saves and settings stay.

The whole guide, with the HOME menu icon and what to do when something goes wrong:
[docs/building-gtav.md](docs/building-gtav.md).

## DLC: the Collector's Edition

Copy the package file from your own Xbox 360 (`Content/0000000000000000/545408A7/00000002`) to
`sd:/switch/gtav-nx/dlc/` and start the game. Its weapons, cars and the Blimp appear in Story Mode. Tried only in the Mac
build so far.

## Voice and sound mods

A mod can change the game's voices and sounds without touching the game's files: it comes as `.xmop` files that hold only
the new sounds. Copy each one next to the archive it is named after, for example `audio_cs.rpf.xmop` next to
`audio_cs.rpf` in `sd:/switch/gtav-nx/data/game/sfx/`, and keep the original. Delete it and the original sounds are back.
A mod made for other game files, or not copied whole, is left out. For mod makers: the format is described in
[xmo.h](sdk/include/rex/filesystem/xmo.h).

Voice packs made for GTA V on PC, for example a dub in your language, can be turned into such files with the
[voice pack converter](https://lolrd.github.io/gtav-voice-converter/)
([source](https://github.com/LoLrD/gtav-voice-converter)). It works in the browser on your own computer and does not need
the game's files.

## Bringing a save from the PC or the old port

To go on with a Story Mode save from the PC version (Legacy or Enhanced) or from an older PC-based Switch port, use the
[save converter](https://quatr3ll.github.io/gtav-recomp-save-converter/?target=switch) by quatr3ll
([source](https://github.com/quatr3ll/gtav-recomp-save-converter)). It works in the browser on your own computer. Back up
your profile folder on the SD card first. It is a separate project: please report its problems on its own page.

## Credits

- [gtav-recomp](https://github.com/andrewnakas/gtav-recomp) by Andrew Nakas: the recompilation this port started from. The
  fixes above 30 frames a second come from its work too, by Andrew Nakas, Akash Mondal and pm-rxtech. So does the host of
  the Lua mods, by pm-rxtech, rewritten here for the Switch.
- [mw3nx](https://github.com/dxmxlxtxxn/mw3nx) by dxmxlxtxxn, after
  [bo2-360-nx](https://github.com/AlvaroEPena/bo2-360-nx) by AlvaroEPena (GPL-3.0): how the consoles find each other for
  multiplayer.
- [quatr3ll](https://github.com/quatr3ll): the HD rumble, the sizes of the HUD, the menus and the subtitles, the full Xbox
  button layout, faster sound mixing and visibility checks, and many fixes.
- [renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base) and
  [katamari-nx](https://github.com/ChanseyIsTheBest/katamari-nx): the base this port is built on, with the fixes and
  optimisations of the other Switch ports of Xbox 360 games. Its own documentation is in [docs/](docs/).
- [reNut](https://github.com/masterspike52/reNut): the Direct3D-level renderer.
- [ReXGlue](https://github.com/rexglue/rexglue-sdk): the recompiler and SDK.
- [MAKO Scaler](https://github.com/eugeniosegala/MAKO) by Eugenio Segala: the MAKO upscaling.
- [Blacklight ReSwitch](https://github.com/lemasterxar5/blacklight_reswitch) by lemasterxar5 and lsfg-deko3d by
  PalindromicBreadLoaf: frame generation on the Switch.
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

# Mods

Every port built on this base can load a player's own files in place of the game's (port 1950). The game's folder is never
changed: take a mod out and the game is as it was.

## For players

1. Make a folder named `mods` beside the program (on the Switch beside the .nro, on a PC beside the .exe).
2. Unpack each mod into a folder of its own in it. Archives (.zip, .7z, .rar) are not read.
3. Start the game. `mods/mods.log` then says for each mod which files are in use, and what was not used and why.

```
mods/
  Better menus/
    media/menu/main.xzp        replaces the game's media/menu/main.xzp
  Old music/
    song01.wma                 replaces the game's one file of this name, wherever it is
```

Where a file goes:

- A file with the path it has in the game replaces that file. Folders above that path do not matter: with
  `Some mod/Copy this/media/menu/main.xzp` the result is the same.
- A path that starts in one of the game's folders and names a file the game does not have adds that file.
- A file alone, without its folders, replaces the game's file of the same name when there is just one.
- Upper and lower case do not matter.

**Two mods with the same file:** the mods are loaded in the order of their names, numbers by their value (`2 b` before
`10 a`), and the later one is used. Put a number in front of a folder's name to choose.

**Leaving a mod out:** let its folder's name end with `.off`, or name it in the settings file:
`mods_off = "Better menus|Old music"`. `mods_folder` in the same file is another folder, or `""` for no mods at all.

What a mod cannot change:

- The game's program (`default.xex` and other `.xex` files): it is built into the port. A mod that needs its own cannot work.
- Packages of downloadable content and saved games. They have their own folders.
- A mod made for the game's files must fit the version of the game the port is made for.

A mod's file that is as large as the game's costs no speed. One that is much larger can need more memory than the game has.

## For whoever makes a port

- The mods are put into the tree of the game's files when it is mounted (`sdk/src/filesystem/mods.cpp`; the rules are in
  `sdk/include/rex/filesystem/mods_rule.h`). The game sees a mod's file in an open, a folder's listing and a size alike.
  Without mods the start looks for the folder once and nothing else changes.
- A file packed by the web installer (`NAME.lz4b`, `.xmo`, `.opcm`, `.hevc`: `media-compression.md`) is replaced by a plain
  `NAME` in a mod. A mod's files may be packed the same way.
- **Archives are replaced whole.** Nothing here looks into a game's own archives. A game that keeps the sizes or checksums of
  its files in another file needs that file made again when a mod replaces one of them. For that, before the game's files are
  mounted, call `rex::filesystem::mods::SetPlacedHook`: it is told the paths the mods have put in place, and
  `mods::PutFile` puts the file you made in front of the game's.
- Mods come before the port's own replacements (`SetHostFileOverride`, port 693), and are not used while the game may write
  to its own folder (`allow_game_relative_writes`): a write would go to the player's mod.
- With a mod's file in place `masseffect_io_preload` reads nothing ahead.
- Tests: `tools/tests/mods_rule_test.cpp`, `tools/tests/mods_folder_test.py`.

The idea comes from SvR2007-NX 1.1.0 (seaman-271) and from nefariousjosiah's WWE-SVR2007-RECOMP. The code here is new, and
leaves out what only that game needs.

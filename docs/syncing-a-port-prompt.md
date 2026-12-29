# Prompt: sync a port with the ultimate base

A fill-in prompt for bringing a port that already stands on this repository, the ultimate base
([renut_nx_ultimate_base](https://github.com/ChanseyIsTheBest/renut_nx_ultimate_base)), up to the base's newest commit, and for
doing what the base's new commits and its prompts now ask of every port. A port is on the base when its
`docs/ultimate-sync.md` names the base commit it is at (a new port from
[porting-a-360-game-prompt.md](porting-a-360-game-prompt.md), or an older one after
[rebasing-a-port-prompt.md](rebasing-a-port-prompt.md)). Those two prompts set a timer that runs this one every 2 days; it can
also be run by hand whenever the base moves. Replace each placeholder below, then paste the whole block into the port's session.

| Placeholder | What it is | Example (Beautiful Katamari's PGR3 neighbour) |
|---|---|---|
| `<GAME>` | The game's name | Project Gotham Racing 3 |
| `<SHORT>` | The port's short name, for its notes and data folders | `pgr3` |
| `<PORT_DIR>` | The port's git checkout on its base branch | `D:\projectgothamracing3\pgr3-nx` |
| `<BASE_DIR>` | Your copy of renut_nx_ultimate_base, fetched | `D:\renut-ultimate\base` |
| `<RYU_DATA>` | The folder of Ryujinx data folders | `D:\New folder\ryu-data` |
| `<SD_FOLDER>` | The one folder on the console's SD card this port may touch | `sdmc:/switch/pgr3-nx` |
| `<CONSOLE>` | Whether console runs are allowed this time, and the console's address | "no console this time" |

```text
Sync <GAME>'s Switch port (<PORT_DIR>) with the ultimate base (<BASE_DIR>): take every base commit since the one this port is
at, do what those commits and the base's prompts now ask of every port, check it, record it, and tell me in one short message.
Console: <CONSOLE>.

1. Where the port is. Read docs/ultimate-sync.md (LAST: the base commit the port is at), docs/<SHORT>-notes.md and the
   progress log. Fetch the base and take NEWEST, its newest commit on main. LAST = NEWEST: one line in the progress log,
   and stop.

2. Read what came, before touching anything:
   - git -C <BASE_DIR> log --oneline LAST..NEWEST: every commit, oldest first.
   - The base's docs/changelog.md entries and docs/ultimate-fixes.md rows since LAST: what each port does, its key and
     default, and whether it changes shader text, the code generation or the device layout.
   - docs/off-by-default.md since LAST: keys that stay off in the base and that a game turns on in its own toml.
   - The prompts and the guides since LAST: git -C <BASE_DIR> diff LAST..NEWEST -- docs/porting-a-360-game-prompt.md
     docs/rebasing-a-port-prompt.md docs/syncing-a-port-prompt.md docs/hand-and-machine-optimising-guide.md
     docs/optimising-functions.md natives/README.md. Every new or changed step or rule there is one for this port too (step 4).
   Write the list (commits, the steps they ask for) into the progress log first.

3. Take the code. Use the base's own copy of tools/ult_port_sync.py (since 2026-12-18 it takes every commit in the range,
   the multi-port ones such as "Ports 945-947" included; an older copy took only "Port N" subjects and silently left
   those out):
     python <BASE_DIR>/tools/ult_port_sync.py --base <BASE_DIR> --port <PORT_DIR> --range LAST..NEWEST --dry-run
   then the same without --dry-run. Every commit: none left out because it does not look important, and --skip only for
   a port that is a copy of this port's own work. Then:
   - conflict blocks: keep both this game's own code and the base's change; when they touch the same lines, the base's
     form with the game's part put back;
   - files listed HAND (the per-XDK files, files this port keeps in its own form, deleted or renamed ones): port the
     change by hand from the base commit's diff;
   - the base's tools/ and tools/tests/ follow the base (copy the files the range changed or added).
   The log is out/ult_port_sync.txt: read every line. For a range of hundreds of commits add --one-step (port 1168): each
   file is merged once over the whole range, not again and again over the conflict marks of earlier commits.

4. What the changes require, each checked in this order:
   a. Code generation. If the range changed the generator, tools/post_codegen.py, tools/codegen_batch*.py,
      tools/localize_native.py, tools/prefetch_ahead.py or the hot lists' tools: make the game's generated tree again from
      its raw code generation output (never post-process a tree that was post-processed already: a second run is wrong).
      Then python tools/copy_writeback_check.py must say 0 (port 1240), and python tools/tests/duplicate_hooks_test.py must
      find no function hooked twice (port 1244: the Switch's link drops one of the two without a word).
      If the port changes the renderer or the runtime itself, four checks of the sources take seconds: tools/tests/dead_way_test.py
      (a short way that a key's default shuts for good, port 1580), tools/tests/windows_names_test.py (names the PC's headers take,
      1579), tools/tests/setting_scope_test.py (a setting read from another file than the one that hides it) and
      tools/cold_callers.py (a thread's loop compiled as cold code because its set-up is marked cold, 1566).
   b. Shaders. If the shader translator (app/thirdparty/reblue-XenosRecomp, shader_common.h) changed: make the shader
      package again (tools/switch_shaders.ps1) and then the DKSH cache (tools/deko3d_variant_cache.py, building.md
      section 3). If uam (app/thirdparty/uam) changed: build the uam tool again (target uam_tool) first, so the host shaders
      and the cache are made with it. (Of the ports 988-1281, both changed: the shader package, uam and the cache once each.) A console log with "blocking (prebuild waits)" lines had cache misses: no GPU
      numbers from it.
   c. Keys. A port the range brought in that is ON by default and changes pictures: look at this game's pictures with it.
      A new key that is OFF in the base and fixes this kind of fault: A/B it in this game, and turn it on in this game's
      toml only on that evidence.
   d. Per-game work the base now expects, as the prompts' new steps say (step 2). For example: the run-ahead helper's
      rules (python tools/runahead_rules.py --gen app/generated --waits <miss_left.txt>, at most 64, into
      app/src/cpu/hot/prefetch_ahead.txt), prefetch rules made with the predictor and, from a console profile, with
      tools/stall_loads.py --write (the loops no recording reached), the composite hook
      (banjo_renut_smaa_after_ps; banjo_renut_composite_after_ps and banjo_renut_ui_follow_ps when the frame needs them).
   e. Hand-written natives, by docs/hand-and-machine-optimising-guide.md, section 3, as it is at NEWEST. Read 3.0 to 3.3 whole
      before you touch one: its two rules of 27 December 2026 come before everything else and hold for every native, the
      new ones, the library's and the ones this port has had for long.
      - Faster by a good margin. Where the function it replaces takes 100 cycles, the native takes 80 or fewer, or it does not
        go in: that is the bare minimum, not the goal. Aim for 50 or fewer; there is no limit to how fast it may be. Both are
        counted with llvm-mca from a linked Switch build (3.0 has the commands).
      - No lazy conversions. The original's own steps written again in C++ are one, however tidy. Start from what the function
        computes, then choose the loops, the data layout and the order of work for the Switch's CPU; the results stay exact.
      - What natives/ has new for this game since LAST: python tools/natives_find.py out/renut_image.bin --xdk <the game's
        XDK build> --csv out/natives_found.csv, each put in the way natives/README.md says, if it keeps the two rules. Not
        those without a loop and under 45 guest instructions: the machine copy of one costs less than its native.
      - After a sync the machine copies are better, so natives that won before may lose now. Count every one on recorded calls
        with tools/native_bench/cycles.py (docs/hand-and-machine-optimising-guide.md, 3.5), before the console is asked.
      - The natives this port has already: every one listed in app/src/cpu/hot/hand.txt whose comment in the code does not yet
        say what 3.0 asks for: what it does differently to need fewer cycles, and both cycle counts. Count it and write that in.
        One that breaks a rule is written again from what the function computes, or taken out, so that the machine copy runs
        again. Begin with those the last console profile samples most. What does not fit into this sync goes on the list in
        docs/ultimate-sync.md for the next one.
      - A new one of this game's own only past the guide's gate (3.1: a console profile, never a PC or Ryujinx one).
      - Each one checked: the guard with 0 differences and counts that show it ran, its refusals counted, and on the console no
        samples left in the machine copy while the native is on. The console part waits when <CONSOLE> does not allow it.
   f. Nothing else: a sync is not a release (no version change, no PGO training).

5. Build and check. The Switch build (and the PC build if the port has one). The tests the range added or changed
   (tools/tests: python ones directly, *.cmake with cmake -P, *.cpp with clang++ as their header says). In the emulator:
   boot, the game's usual route, pictures against the last ones before the sync, no errors in the log; the verify keys a
   new port names (for example banjo_renut_snapshot_deltas_verify) where it touches what they check. Anything broken:
   find which commit (bisect the range by building halves), fix it or take that commit out for now, and say which.
   If the range has port 1800's new default (28 December 2026: renut_direct on, no render thread): run once with
   renut_direct_verify = true (0 differences), and on the console the heaviest scene with renut_direct true and false; where
   the drawing thread sets the frame rate and false is faster, write renut_direct = false into the game's toml. Reported by
   MasaGratoR: no render thread may be slower in a game with few draws (below 1,000 a frame) made by a very busy thread
   (over 70 % of its core): do not leave the comparison out there.

6. The console, only if <CONSOLE> allows it. Arrange the Switch with the other port sessions first (the shared claim
   file); never take it mid-run. On the SD card touch only <SD_FOLDER> and delete nothing (renames only, put the player's
   files back). An A/B of the synced build against the one before, on the game's own scenes (tools/console_scenes.py),
   and the console checks the new prompt steps ask for. Without the console: list those checks for later.

7. Record it in docs/ultimate-sync.md: NEWEST, the date, the commits taken, the conflicts and how they were resolved, the
   HAND ports, the prompt steps done, the steps left (console ones) and why, every key turned on in this game's toml
   with its evidence, and the natives: each one looked at, its two cycle counts, and whether it was kept, written again or
   taken out; and the ones still to look at.

8. Commit: one commit, "Sync with the ultimate base at <NEWEST>", with my GitHub noreply address; check it for personal
   details (names, email addresses, home or user paths, home-network addresses) first. No push without my say.

Rules:
- Everything the base brings comes in: no commit left out because it looks unimportant, none taken half.
- No clock changes and no compiler-flag changes from any port; keys that are off in the base stay off unless this
  game's own A/B says otherwise.
- The console and the PC are shared with other port sessions: one Ryujinx run at a time, no two builds at once, never
  build during an emulator run.
- No downloads, no system setting changes, no git push without my say.
- Keep the progress log current as you go.

When done, tell me in one short message:
- LAST -> NEWEST, how many commits, what they brought that matters to this game
- what was regenerated or rebuilt (code, shader package, DKSH cache, uam)
- the prompt steps done, and the ones that wait for the console or for me
- the natives: how many were put in, written again or taken out, and how many are still to look at
- what was checked and how (tests, emulator, console or not), and anything that broke and what was done about it
- anything that needs my decision
```

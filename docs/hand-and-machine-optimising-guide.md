# Hand- and machine-optimising guest functions: a guide for 360 ports on the base

Written 2026-11-11 by the sasrt-nx (Sonic & All-Stars Racing Transformed) session at the user's request, for the ultimate
base (RR6). It distils what SASRT built and measured on the console: the tools named are sasrt-nx's (most came from
katamari-nx, banjo-nx and sa2-nx and are in the base under the same names). Numbers are SASRT's own unless said.
Section 3, hand natives, is from tabletennis-nx (Rockstar Table Tennis, 2026-12-28) and its forty natives.

> **In the base** (added with port 81, 2026-11-11). The guide is sasrt-nx's, kept as it wrote it; where the base's names
> differ:
> - `build_switch.ps1 -Final` is `tools/build_switch.bat` (everyday) and `tools/build_switch_release.bat` (the released
>   NRO): on the Switch both build without guard forms and with the copies in place by default (ports 78 and 81).
>   `-GuardForms` is `tools/build_switch_guard.bat` (app/out/switch-guard: hooked, with the forms) or `GUARD_FORMS=ON`;
>   `-InPlace` is `IN_PLACE=ON` / `OFF` of build_switch.bat.
> - `pgo_cycle.ps1 -InPlace` (out\nx-inplace, pgo-inplace/) is the three steps in [building.md](building.md): an
>   instrumented folder, `python tools/pgo_merge.py <folder with the streams> pgo-inplace`, then
>   build_switch_release.bat (CMake `BANJO_PGO_DIR_IN_PLACE`). `pgo/` holds the hooked form's profile.
> - `tools/profile_breakdown.py` came to the base with port 83; the map is the build folder's own
>   (`app/out/switch/renut.map`, not `out\nx\sasrt.map`). `tools/switch_hot_pcs.py` is in the base. `perfab.py` is
>   sasrt-nx's and is not.
> - `stacks_profile.flag` is the SDK's and works the same way here; the log names are the base game's, not `sasrt_NNN.log`.
> - The base's hand natives' keys are `banjo_hand_*`, not `sasrt_hand_*`. `SASRT_LOCALIZE_LIVE_OUT`,
>   `SASRT_LIVE_OUT_LISTS_NAMED`, `SASRT_HOT_LR_ELIDE` (OFF by default in the base, port 84), `sasrt_test_vmx_fuzz` and
>   the in-run A/B `banjo_renut_ab_target = 70` keep their names (A/B 70 does nothing in an in-place build).
> - Beautiful Katamari's results for in-place copies are in [ultimate-fixes.md](ultimate-fixes.md), row 81.
> - Section 4, step 1's OBJECT libraries are in the base's LTO and PGO since port 89
>   (`BANJO_SWITCH_SDK_OBJECT_OPT`).

There are three tiers, cheapest first:

| Tier | What | Who writes it | Where it lives |
|---|---|---|---|
| Codegen passes | text rewrites over the whole generated tree (flags, byte swaps, locals, constants, float modes, ...) | a pass, once, for every game | `tools/*.py` run by `tools/post_codegen.py` |
| **Machine copies** | a hot function's text re-made with guest registers as C++ locals and its callees inlined | `tools/localize_native.py`, from a list | `app/generated/hot/n_<ADDR>.h`, compiled in `banjo_hot_shard_*.cpp` |
| **Hand natives** | a hot function written anew from what it computes (section 3) | a person or an agent, per function | `app/src/cpu/hot/banjo_hand_natives.h` + `hand.txt` |

**Set expectations first.** On SASRT the biggest single CPU win was PGO + LTO (render thread 30.9 -> 24.6 ms, game
thread 29.8 -> 24.6 ms, +9.2 % fps). Hooked machine copies were about neutral; copies *in place* gave -2 % process CPU
and -4 % on the game thread. What hand natives give depends on how they are written. SASRT's, made from the copy's text with
the hot part changed, took 7-26 % off their own functions, rarely measurable on the whole frame. Table Tennis' forty, written
anew from what each function computes, took a third off the CPU time of a frame and the game from 35 to 58 fps (3.1). So:
PGO + LTO and copies in place for every game, and rewritten natives for the hot functions of a game that is CPU-bound.

---

## 1. Measure before touching anything

1. **Which limit are you at?** In SASRT's log, the `[renut] 10.0 s: ... GPU x ms a frame` lines and the profile's
   per-thread CPU say whether the GPU or a CPU thread holds the frame. With dynamic resolution on, a GPU saving shows up
   as a higher average 3D height, not as fps; a CPU saving on a thread that is not critical shows nowhere.
2. **Stack samples on the console.** `switch_profile_stacks = true` in the toml, or an empty `stacks_profile.flag` in
   `/switch/<port>/logs/rex/`. The SDK's sampler then writes `logs/rex/rex_profile.log` (the run before it:
   `rex_profile.prev.log`). `switch_profile_stacks_thread = "Main"` samples one thread only. No screenshots during a measured race: the bot's pixelPeek
   stalls the game ~250 ms.
3. **Break the profile down** with the link map of the same build:
   `python tools/profile_breakdown.py PROFILE --map app/out/switch/renut.map --from-report N --to-report M --top 12` gives, per
   thread, its CPU and the split hand / machine / generated / renderer / runtime, then each thread's hottest functions.
   If "generated" is near 0 %, every hot function is already a copy or a native. With LTO the map no longer says which file a
   function came from, so "generated", "renderer" and "runtime" mean nothing there: `python tools/switch_hot_bulk.py PROFILE ELF` lists
   what still runs as generated code.
4. **Look inside one function** before deciding anything about it:
   `python tools/switch_hot_pcs.py PROFILE ELF "sub_8286C230" "Main XThread" 0 12 64` (the start of the thread's name, the first
   report to count, how many windows, their bytes) prints the hottest instruction windows with disassembly. A copy in place is
   `sub_<ADDR>`; `n_<ADDR>` is a copy in a hooked build, or a native. This is what tells you whether a rewrite can remove the cost (a stack round trip, a byte-swap chain, an
   `msr fpcr`, a byte-at-a-time store loop) or whether it is arithmetic you must keep.
5. **Compare runs properly**: `perfab.py`-style per-thread CPU from the profile (exact `svcGetInfo` ticks), the same
   track, the same clocks (check the profile's `clocks:` line), the same toml. Run-to-run noise on process CPU is about
   +-2 %, on small threads +-5-8 %: one race pair proves only bigger differences. The in-run A/B (`banjo_renut_ab_target =
   70` sends every copy's hook to the original in alternate 4 s halves) removes scene noise for hooked copies.
   A port's own A/B targets: take numbers from 100000 up. (Port 188 kept 256-511 for ports; the base has since used
   numbers there and past 1000 itself. The key goes to 999999 since port 1553.)
   `python tools/ab_halves.py LOG` sums the halves per target (GPU, CPU, per draw); `--pairs` keeps only the lines
   whose halves are within 15 % of each other in draws a frame. Pick the half length and the number of targets so the A/B
   cycle does not match a loop of the game's own (banjo-nx, port 235: N&B's title loop repeats every ~180 s, as
   three targets of 30 s halves, so each target kept meeting the same scenes).
   What the columns of a `[renut A/B]` line are (ports 1590, 1593): "render thread" is the mean of its busy time,
   "render's middle frame" the frame in the middle of the half (a few frames that waited for something do not move it),
   "render's own CPU" the kernel's count. "main thread" is **the thread that calls Swap**; "Main XThread" is the
   game's first thread, printed only where another thread swaps. In Katamari the drawing thread swaps, so a change to
   the game's own code shows under "Main XThread" and a change to the state setters or draws under "main thread".
   Before believing a small number:
   - `log_file_writer = true` beside `log_level` (else the threads that log write to the SD card themselves: 170 ms at
     every 10 s report, console, 2026-12-27). A build before port 1590 counts that as the render thread's work.
   - Put a target that does nothing in the same run (1, precise barriers, on deko3d): what it shows is the noise.
   - See that the build has the code: for a change the code generation makes, look its function up in the build's map
     (address 0: the linker threw it out). A key that is "on" in the log does not say so.

---

## 2. Machine copies

### 2.1 What the transform does

`tools/localize_native.py` takes a root function and the closure of its callees (up to `closure=` lines, members up to
`member=` lines) and writes one C++ function in which:
- guest registers are C++ locals (`l_r3`, `l_v12`, ...), not `ctx` fields: the compiler keeps them in machine registers,
  which it cannot do with `ctx` (any guest store may alias it);
- the closure's members are inlined, registers staying local across those calls;
- at a real call (a callee outside the closure) the registers that callee can reach are written to `ctx` before and read
  back after; at the return, the registers a caller can read (LiveOut, idea 37) are written back;
- extras ride along: merged `stvlx/stvrx` pairs and `stvewx` quads (idea 57 / port 74), link-register move elision
  (idea 47), pointer-chase prefetches (52), store-card runs (39), the fast VMX forms (port 72), the lane pass.

Functions it refuses (it says why): the global lock, `setjmp`, host calls inside. (Atomics, `lwarx/stwcx`, are copied since port
70; the guard stops in front of them.)

### 2.2 Choosing what to copy

- `tools/switch_hot_bulk.py PROFILE ELF [PROFILE ELF ...] --write app/src/cpu/hot/localized_bulk.txt --merge` makes
  the bulk list from console profiles: every function still running as generated code with `--min-samples` samples,
  leaving out tiny leaves (`--tiny 12`: the generator inlines them already) and small functions
  (`--min-instructions 40 --small-keep-samples 50`, idea 30; these are the defaults): behind a hook a small function is
  slower than the generated one, because its callers can no longer inline it. For copies in place, `--min-instructions 0`
  takes the small ones too.
- `app/src/cpu/hot/localized.txt` is the hand-picked list (each its own hook in `banjo_hot_guest.cpp`); line options:
  `off`, `replaced`, `key=`, `closure=`, `member=`, `inline=`, right after the address (after the first other word
  the rest is a comment).
- Better than a profile per scene: the PGO counts you already collect record every function's execution count; a list
  from them (`--pgo pgo-inplace`) covers scenes the stack sampler never saw. Do NOT copy everything: cold code is barely exercised by races or
  the guard, so a bug there reaches players, for no measurable gain (the user's call on SASRT).

### 2.3 Hooked or in place

| | Hooked (`SASRT_HOT_IN_PLACE` OFF) | **In place** (ON) |
|---|---|---|
| the generated function's symbol | a hook: state byte, guard, key, then the copy | the copy itself |
| copy entry | `[[gnu::noinline]]` | inlinable (`BANJO_HOT_NATIVE_SPEC`) |
| the original | kept (the guard's reference, the key's off path) | dropped by LTO when nothing else names it |
| per-copy keys, in-run A/B 70 | yes | no (build switch; `off` in the list keeps the original) |
| guard | yes (with guard forms) | no: guard runs use a hooked build of the same list |
| SASRT race (each with its own PGO + LTO) | baseline | process CPU -2.0 %, game thread -4.1 %, NRO -4.1 MB |

**Ship in place; guard with hooked.** The copies' code is identical in both forms, so a guard run of the hooked build
verifies what the in-place build runs. Each form needs its own PGO profile (`pgo_cycle.ps1 -InPlace` uses
`out\nx-inplace` and `pgo-inplace/`). Hook dispatch itself is cheap (Blur measured the stubs at 0.4 % of CPU): what the
hook costs is the inlining it blocks and the duplicated code.

### 2.4 Build switches and lessons (each was measured or caused a bug)

- **`-ffp-contract=off` and `-fno-strict-aliasing` on every target that compiles copies, and on the LTO link.** GCC's
  default fuses separate guest `fmul` + `fadd` into an FMA; the LTRANS stage fuses too unless the link repeats the flag.
- **Guard forms only in guard/verify builds** (idea 27, `SASRT_HOT_GUARD_FORMS`, OFF with `-Final`): about two thirds of
  the copies' code. Shipping builds call every copy directly.
- **Never compile the shards with `-Os`** (idea 58, reverted): GCC then left `CRRegister::compare`, the flush-mode
  switches and the conversions out of line (24,000 calls from 700 copies), which showed on the game thread. PGO already
  optimises cold blocks for size.
- **A hook whose copy is off is the worst case**: the hook stays, the inlining is gone. Remove the line instead.
- **Any change to the list, the generator or a post-codegen step changes generated files: run a PGO cycle.** A stale
  profile is dropped silently for every changed function (`-Wno-coverage-mismatch`); SASRT once lost 9 % fps that way.

### 2.5 Verifying copies (the guard)

- Turn it on with `banjo_hot_guard_calls` (first N calls of each thread compared) and `banjo_hot_guard_period` (then 1 in
  P); the dense check is 4000 / 64. **Run it on the emulator (Ryujinx) or the PC, not the console**: it runs both forms of
  every checked call and the console crawls (the user's rule). It needs a build with guard forms (`tools/build_switch_guard.bat`, or the PC build).
- Read the summary line: `N calls compared, M not comparable (stopped in both forms with the same stores before the
  stop)` (a real call ends the comparison; the stores up to it were equal), `K differed once and not when repeated`
  (another thread changed the inputs: harmless), `differences: D`. A `DIFFERENCE` line that repeats 3 passes in a row is
  real, and the copy switches itself off for the rest of the run.
- **The guard is blind to anything both forms share**, so those need their own checks:
  - helpers both forms call: the lane helper (`vec_lane.h`) and the VMX float macros have start-up self-checks and a
    console fuzz (`sasrt_test_vmx_fuzz`);
  - **registers LiveOut calls dead are not compared**: a wrong LiveOut (a caller does read the register) is invisible to
    the guard and shows up later as a game bug. If you cannot validate LiveOut for a game, ship with
    `SASRT_LOCALIZE_LIVE_OUT=0` and `SASRT_LIVE_OUT_LISTS_NAMED=1`;
  - forms built in different translation units: Viva found 8 differences that came from idea 47 (LR elision) eliding the
    save in one form and not the other. Keep a root's two forms and every member they reach in the same TU and under the
    same defines; when in doubt, build with `SASRT_HOT_LR_ELIDE=OFF`.
- A guard difference in a volatile register (r0, r11, r12, ...) after the return is usually a dead register the
  conservative LiveOut compares; confirm by checking that no caller reads it before writing it.
- A store through a null pointer (guest page 0) has its first byte cleared by its own card mark in the PC census build, so a right copy
  looks wrong there.
- memcpy-like copies "differ" when another thread writes the source between the two runs: the guard repeats up to 3
  passes and rolls back; a buffer that is rewritten continuously can still show one.

---

## 3. Hand natives

A hand native replaces the machine copy of one guest function with code written for the Switch's Cortex-A57 from what the
function computes. The numbers are Table Tennis', from forty natives measured on the console. The work goes in this order:

1. Pick the function (3.1).
2. Write the plan, one page, before any code (3.2).
3. Write the native from the plan (3.3, 3.4).
4. Let the bench judge it: `python -I tools/native_bench/nb.py judge <ID>` (3.5, 3.6).
5. Wire it (3.8), then see it run and win on the console (3.7).

Paths are the base's. In Table Tennis' own tree `natives/tabletennis/fast/` is `app/src/cpu/hot/natives/`.

### 3.0 Two rules for every native (the user, 2026-12-27)

A native that breaks either one is not put in.

1. **It must take substantially fewer cycles than the function it replaces.** 80 % of the replaced function's cycles is the bare
   minimum; aim for half.
2. **Lazy conversions are not allowed.**

**What a lazy conversion is.** The original's own steps written again in C++: the same loads, the same arithmetic, the same order,
one item at a time, with nicer names. The machine copy already is that translation, and GCC has already scheduled it well, so a lazy
conversion cannot win and often loses.

This one was real. Table Tennis' first native for its cloth solver (`82341EF0`), its inner loop:

```cpp
for (int k = 0; k < 8; ++k) {                       // LAZY: one constraint at a time
  const V t4 = pa[k], t9 = pb[k], t11 = rec[k];
  const V t10 = simde_mm_sub_ps(t4, t9);
  const V t12 = Splat<1>(t11);
  const V t13 = simde_mm_dp_ps(t10, t10, 0xEF);     // a sum across the vector
  const V t14 = simde_mm_add_ps(t12, t13);
  const V t15 = REX_VREFP(t14);                     // one reciprocal for one constraint
  // ... seventeen more lines, t16 to t32, one a guest instruction
}
```

It took 546 cycles for eight constraints. The machine copy it replaced took 400, and the game got slower. Written again from the
formula it takes 161 (`n_82341EF0.h`; the function's plan is in 3.2):

```cpp
const f4 length2 = add(add(xx, yy), zz);            // REWRITTEN: one operation is four constraints
const f4 t = sub(k.one, mul(rcp(add(rest, length2)), add(rest, rest)));
const f4 stiff = sel(gt(rest, length2), give, k.one);
const f4 fa = mul(t, sub(k.c, mul(mul(share, k.step), stiff)));
const f4 fb = mul(t, mul(mul(sub(k.one, share), k.step), stiff));
m.a[0] = maddk<0>(d0, fa, a0), m.b[0] = maddk<0>(d0, fb, b0);   // and so for 1, 2 and 3: a particle each, its factor by lane
```

(One known difference: in about 1 of 50,000 changed calls a tag beside a position is +0 where the game has -0. No recorded call has it.)

It is a lazy conversion if any of these is true:

- It was made from the PowerPC, the recompiler's C++ or the machine copy's text by renaming, tidying or a script.
- Its loops, branches and loads match the original's one for one.
- It handles one item a pass where the items do not depend on each other.
- It keeps the guest's habits: registers with new names (`r11`, `v0`, `t14`), values stored to the guest's stack and read back, a
  byte swap on a value that is only moved, `ctx` fields used as variables.
- It is a wrapper: it tests something, then calls the original or the copy for the usual case.
- Its comment tells what the instructions do, and not what the function is for.

The test: say in one sentence what the native does *differently* to need fewer cycles. If you cannot, it is a lazy conversion.

### 3.1 Which function, and what to expect

**Use what exists first.** `python tools/natives_find.py out/renut_image.bin --xdk 2.0.NNNN --csv out/natives_found.csv` lists the library's
natives whose original is in your game (`natives/README.md`). **Then count them (3.5, `cycles.py`) before you keep them.** Many were written when the
machine copies were worse.

**Leave small functions alone.** Two games counted their library natives against today's copies on 2026-12-29, on recorded calls in the finished
Switch programs. In Table Tennis 45 of 56 took more than 80 % of their copy's cycles: 41 came out, 2 were written again. In Beautiful Katamari 101 of 129 came out:

| Katamari's functions | Counted | Native costs as much as the copy, or more | Half of them cost over |
|---|---|---|---|
| no loop, under 45 instructions (getters, fills, forwarders) | 81 | 72 | 1.5 times the copy |

A copy of a getter is 5 cycles: the code generator already knows which page a value lies on, which registers nobody reads and that nothing
can alias. The native asks all that at run time, and that alone is 5 to 15 cycles. With the 101 out, Katamari takes 3.2 % less CPU on the console (all threads, hub,
two runs of each). `tools/port_natives.py` leaves such functions out (`--small`).
**Count by size where a size matters, with the sizes of real calls:** memcpy won at 972 bytes (57 %) and lost at 4 (125 %),
and most of Katamari's calls are 4 bytes. Table Tennis' recorded sizes gave 40 to 99 %, and it stayed there. XMemSet lost for another reason: the copy clears
whole lines with `dc zva`, the native stores them.
What still won in Katamari: 4x4 products (64 %), memset of 16 to 100 bytes (55 %), the word copy (24 %), bodies moved (57 %), a chain of matrix products whose stack
round trips went (65 %), filling the reverb's delay lines (45-53 %).

**What forty rewrites gave.** Table Tennis in a match at 1020 MHz, all natives switched off and on every 4 s: 34.8 fps off, 59.9 on; the CPU of
all threads 73.7 ms a frame off, 48.9 on. Always on, as a player has it: 58.2. That was a CPU-bound game, built without PGO and LTO.

**What a function's work is decides what the console shows.** Per cent of the machine copy's time, so lower is better. "Estimate" is
llvm-mca, "console" is measured there:

| Kind of work | Function | Estimate | Console |
|---|---|---|---|
| **Arithmetic over many independent items** | `82155A10` skinning | 22 | 15 (s) |
| | `820FB190` cloth kept near its pose | 6 | 12 (s) |
| | `8233A020` cloth against a cone | 20 | 31 (s) |
| | `820ECA18` normals and tangents | 21 | 34 (s) |
| | `8233A878` cloth against a triangle mesh | 25 | 38 (s) |
| | `82339D68` cloth against a capsule | 27 | 42 (s) |
| | `823423A8`, `82341EF0` distance constraints | 35, 40 | 50, 51 (s) |
| **Work that need not be done at all** | `82414070` 512 sines and cosines a frame | 8 | 9 (t) |
| | `82148778` the part of a box the camera sees | 4 | 15 (t) |
| | `8213E6B0` eight records copied | 29 | 18 (t) |
| **Pointers, small objects, virtual calls** | `82249590` an animation clip sampled | 20-28 | 58 (t) |
| | `8244A540` changed parameters to the device | 23 | 62 (t) |
| | `824039B8` a byte-code interpreter | 26-35 | 67 (t) |
| | `82400C20` a walk over 1000 objects in memory | 22 | 89 (t) |
| **Mostly calls to other functions** | `82159148`, `8215A1F0` an effect's states | 45, 46 | 74, 82 (t) |
| | `820FCE88` a shirt's points, then `820ECA18` | 12 | 83 (t) |
| | `8225E560`, `82226048`, `8213F210` models, states, meshes drawn | 44, 41, 55 | 85 (t) |
| | `820F0C20` a bucket of draws | 22-30 | 90 (t) |
| | `82342BF0`, `82343040` a step of cloth and of the net; the solvers they call were natives both times | 21, 28 | 100, 102 (t) |

(s): the function's own code a frame, by stack samples, natives off and on; about 5 to 8 points either way. (t): timed call by call with
everything the function calls. Functions of 1 us a call and less are left out: the clock and the door take a good part of what is measured there.

- **The best targets are loops of plain vector arithmetic over independent items.** The amount of arithmetic stays about the same. What
  goes is the stack traffic and the waiting: one item at a time is a chain of results, each needing the one before, and the core
  stands idle between them. Four or eight items side by side fill it. A *flat* profile inside such a loop is a good sign.
- **What is not worth doing at all is worth the most.** Look for it before you look at the arithmetic.
- **Count the function's own time, not the time it is on the stack.** If most of it is in callees, take the callees.
- **Time spent waiting for memory shrinks little**, and llvm-mca does not see it. Fewer loads, a prefetch of the next object and not
  visiting anything twice help; vector code does not.

**The gate.** Write a native when all of these hold:

1. A console profile shows the function (section 1, step 2). A PC or Ryujinx profile does not count.
2. Its thread limits the frame, **or the cores are full**: then CPU saved on any thread helps every other.
3. Its own time is worth it: own milliseconds a frame x (1 - the console share its kind reaches in the table).
4. It runs as a machine copy already, because that is what the native has to beat.
5. You can name what will go: the waiting, the work nobody needs, the spills, the calls. `tools/switch_hot_pcs.py` shows where the
   samples lie. Signs of removable cost: loads of a value just stored, stack stores and reloads, `msr fpcr` pairs, the same input
   read for every item, byte-at-a-time stores, one reciprocal or square root an item.

Leave atomics (`lwarx` / `stwcx`): they cannot be checked by running them twice.

### 3.2 The plan comes first

Write these eight answers down before the first line of code, and put them into the comment at the top of the native. If one cannot be
answered, read on; if the fourth is weak, stop here.

1. **What it computes**, in the game's terms: the formula, every input, every output, the layout in memory.
2. **What real calls look like**: `nb.py regs` for the sizes, `nb.py paths` for the loops' passes and the branches no recording took.
3. **Where its time goes**: own code or callees, and which cost from the list above.
4. **What will be different**, in one sentence. This is the lazy test of 3.0.
5. **Which items are independent**, and what forces an order (a result read by a later item, stores that may overlap).
6. **The cycles expected** for one item, native and copy. Under 50 %, or find a better way.
7. **What it will refuse**, and what proves that such a call does not happen in play. Best: nothing.
8. **Where the exact result is at risk**: rounding steps, order of sums, -0, NaN tags, words the original leaves unset.

The cloth solver's, as an example:

1. Distance constraints, one sweep. For particles A and B with D = A - B, L2 = |D|^2 and R2 the rest length squared:
   `t = 1 - 2 R2 / (R2 + L2)`, `k = L2 < R2 ? give : 1`, `A += D t (c - share step k)`, `B += D t ((1 - share) step k)`. r3 = count,
   r4 = particles (16 bytes), r5 = records (two halfword indices, R2, share, give), f1 = step.
2. Mostly 3344 constraints a call, eight a pass, 418 passes. Every instruction of the original was run by a recording.
3. All of it is its own code. Samples of the copy: 48 % on stack spills.
4. The scalars of four constraints are computed as one vector each, so one reciprocal serves four and no sum goes across a vector.
5. The eight of a pass are independent, all read before any is written. The passes are not: the order of the stores stays.
6. 161 cycles against 400 for eight: 40 %.
7. Nothing.
8. A particle's fourth word is a tag: a NaN nearly always, a number for some. A particle named twice in a pass keeps the last write.

### 3.3 Patterns that won

From `natives/tabletennis/fast/`: what the game did, what the native does, and the console's per cent of the copy. `f4` is four
floats, lane k the guest's word k; the names are those of `tt_simd.h`.

**1. Four items side by side, one vector a component.** The solver in 3.0. Transpose only what the scalars need: there the positions
stay as they lie in memory and take their factor by lane (`maddk<2>(d2, fa, a2)`). 51 %.

**2. A sum of rows instead of dot products.** A matrix times a vector as three or four dot products needs a sum across a vector for
each. As a sum of the matrix's rows it needs none:

```cpp
TT_INLINE f4 Transform(const Matrix& m, f4 v) {     // n_82155A10.h, skinning
  return add(add(mulk<0>(m.r0, v), mulk<1>(m.r1, v)), add(mulk<2>(m.r2, v), m.r3));
}
```

The order of the additions is the original's dot product's, so the bits are the same. Two vertices a pass, because one alone is a
chain. 15 %.

**3. One division for four items.** Gather what divides first, then do the rest of the work while the estimate runs:

```cpp
const f4 det = sub(mul(low(ab1, cd1), high(ab2, cd2)), mul(low(ab2, cd2), high(ab1, cd1)));   // n_820ECA18.h
const f4 r = rcp(det);                              // the determinants of four triangles
return madd(r, nmsub(r, det, one), r);
```

34 %.

**4. Dismiss many items with one test.** The net against the ball (`n_82338998.h`): the game transformed all 446 particles for every
call, and mostly the ball was nowhere near. The native puts a box around 32 particles, and one comparison sends the box away. What is
left is worked out exactly. The box needs a margin for rounding, and a NaN must never dismiss it.

**5. Stages with masks instead of a branch an item.** Cloth against a triangle mesh (`n_8233A878.h`): stage one decides all particles in
blocks of 256, four at a time, by masks alone, and 75 % need nothing more. Those that touch their triangle go into a list without a
branch (it grows by the mask's bit), which gets its own loop. 38 %.

**6. Once a call, not once an item.** An animation clip (`n_82249590.h`): the game worked out floor, fraction and sample numbers anew for each
of about 100 curves, for the same time. The native places the time once. 58 %.

**7. What never changes becomes a table.** The sprites' axes (`n_82414070.h`): sine and cosine of the same 512 angles every frame. The
results are 4 KB of constants, taken from the game's own two functions. 9 %.

**8. Ask first whether there is anything to do.** An effect's parameters (`n_8244A540.h`): 40 of 72 recorded calls changed nothing, and
the game walked sixteen masks to find that out. The native asks for all sixteen at once. 62 %.

**9. Break a chain of loads by guessing and checking.** A linked list (`n_823FF588.h`): each load waits for the one before, but nearly every
link leads to the node right behind. So the next eight nodes are loaded at once and their links are compared with what they must be. At
the first that leads elsewhere the walk goes on from there.

**10. Write small callees in.** Joining two animation frames (`n_8224C4B0.h`): the class is known by its vtable's address, so one compare
replaces the virtual calls, and an unknown class still gets the real call.

Also: mark store cards once for a block, after its stores. Never byte-swap a value that is only moved. Put rare paths into a
`[[gnu::noinline, gnu::cold]]` function. Leave out what the original computes and nobody reads.

### 3.4 What must be exact

The result is bit for bit the original's. (The user's exception: an audio native may differ if it sounds right.)

- **Every byte written outside the original's own dead stack frame**, every callee-saved register, r1, and the return value.
- **Any other register a caller relies on.** A game built with link-time code generation may keep a value in a register it knows the
  callee leaves alone. `nb.py returns <ID>` shows what the callers read after the call. The bench compares r3, f1 and v1 only: prove any
  other register by hand.
- **The rounding steps.** A `vmaddfp` stays one fused operation; a `vmulfp` and a `vaddfp` stay two. Scalar `fmadds` computes in double
  and rounds to single once. The estimates are the recompiler's macros (`REX_VREFP`, `REX_VRSQRTEFP`, `REX_VMADDFP`, `REX_VNMSUBFP`,
  `REX_VLOGEFP`).
- **The order of additions.** Swapping the two operands of one sum is free. Regrouping a sum is not.
- **Denormals** (numbers below 1.2e-38). The PC build flushes them to zero in vector code only: follow where the original switches
  (`ctx.fpscr.enableFlushMode()`). **The Switch build flushes them always** (`BLUR_FPCR_ONE_MODE`), so there `weight > 0.0f` in single
  precision is false for a loaded one, and the game's, made in double, is true. Compare the bits: `bits - 1 < 0x7F800000u`. The PC bench cannot show
  this, the replay does. Clang turns `0 > a - b` into `b > a`, which differs when `a - b` is flushed.
- **-0.** Sums that start from a zero turn it into +0.
- **The order of stores**, only where two may hit the same address.
- **Store cards** for every page written, after the stores: whoever clears a card and then reads must not find the old bytes.
- **The fourth lane.** It is often a tag (a NaN), and constants in memory are often (1, 1, 1, 0). Look with `nb.py peek` before you use it.
  `vsel vD, vA, vB, vC` takes vB where the mask is set: `sel(vC, vB, vA)`.

Allowed to differ: the bytes of the dead frame, and which NaN results where two meet. `judge` counts changed calls that differ only in that
apart and does not fail them. Write it into the native's comment.

### 3.5 Counting the cycles

**llvm-mca** is LLVM's machine code analyser. It takes a piece of ARM code and works out how many cycles a Cortex-A57 needs for it,
from LLVM's model of that core. `nb.py arm <ID>` runs it for every loop of the native and of the machine copy.

**`arm` counts all the code between a loop's first and last instruction as if every pass ran it.** That is right for straight loops of
arithmetic and too much for a loop with rare paths in it. There, cost the instructions the usual pass really runs, by hand (`START` and
`END`: the path's addresses in a linked Switch build; for a path in several pieces, one line of `objdump` each):

```bash
aarch64-none-elf-objdump -d --no-show-raw-insn --start-address=START --stop-address=END ELF \
  | grep -E '^ +[0-9a-f]+:' | sed -E 's/^ *[0-9a-f]+:[[:space:]]*//; s/[[:space:]]*(\/\/|<).*//' \
  | grep -vE '^(b|b\.[a-z]+|cbn?z|tbn?z|bl|blr|br|ret|adrp?|nop)\b' > loop.s
llvm-mca -mtriple=aarch64 -mcpu=cortex-a57 -iterations=60 -instruction-info=0 -resource-pressure=0 loop.s
```

(objdump is in `C:/devkitPro/devkitA64/bin`, llvm-mca in `C:/devkitPro/msys2/clang64/bin`.) "Total Cycles" / 60 is one pass. `-timeline
-timeline-max-iterations=1 -timeline-max-cycles=0` shows who waits for whom: long rows of `=` are a chain of results to break up.

**Compare per item, weighted by the real call sizes**: cycles a pass / items a pass, plus what is done once a call. A loop that is
twice as fast after a slow set-up loses on short calls.

**The console shows less than the estimate: plan for 50 % or less.** Seven of the eight arithmetic loops in 3.1 took 6 to 15 points more than
estimated. For pointers and calls the estimate says very little: 23 % became 62, 22 % became 89. The tool takes every load to hit the
first cache and every branch to be guessed right, and it counts nothing for a call.

What the operations cost in that model (LLVM 22.1.8; vectors of four floats; "each" = cycles until the next one can start):

| Operation | Result after | Each | Note |
|---|---|---|---|
| `fadd`, `fmul` .4s | 5 | 1 | both vector pipes; the scalar form takes one, so two scalars a cycle |
| `fmla` .4s | 10 | 1 | 4 from sum to sum: a running sum by `fmla` is no long chain, a product fed into the next one is |
| `fdiv`, `fsqrt` .4s | 34 | 34 | blocks the pipe: use the estimate and its steps where the original does |
| `frecpe`, `frsqrte` / `frecps` | 5 / 9 | 1 | |
| `trn1`, `trn2`, `rev32`, `dup` | 3 | 0.5 | |
| `zip1` (and `faddp`) | 6 (9) | 1.5 | three operations. GCC writes `vtrn1q_f64` as ZIP1: name TRN1 in assembly (`lows2` in tt_simd.h) |
| `ldr q` | 5 | 1 | `ldp q, q`: 6 and 2, no gain over two `ldr` |
| `str q` | - | 2 | `st4` of four vectors: 8 |
| `fmov` vector to integer register | 5 | 1 | keep a decision in the vector unit until there is one for many items |

32 vector registers: past about 28 live values GCC spills, and `nb.py arm` shows the stack operations of each loop.

**A whole call, with no loop counts to guess:** `python tools/native_bench/cycles.py <ID> captures --calls 4 --each` runs a recorded call through the finished
Switch program's own instructions, copy and native, callees included, and prices what was executed. For natives that have no file of their
own (the library's), two whole programs: `--programs COPIES.elf NATIVES.elf`, the first generated and built with their lines out of `hand.txt`. The
README beside it says what its lines mean.

### 3.6 The bench

`tools/native_bench` judges a native in about a minute, without the game. It replays calls recorded in play, through the game's own code and
through the native, and compares what a caller can see. Its README has all commands and how a port sets it up.

```text
python -I tools/native_bench/nb.py judge <ID> --native "L2*365" --copy "L1*365"
```

(`L2*365`: loop L2 of the native goes round 365 times a call.) It ends with PASS, FAIL, or NOT JUDGED while something is missing:

| It checks | FAIL when |
|---|---|
| Every recorded call of every session | one differs, faults or is refused |
| The same calls with other words below r1 (zeros, any bits, floats) | one differs, faults or is refused |
| Up to 60,000 changed calls, three seeds (a slow function gets fewer: `--seconds`) | one differs in more than a NaN, or faults |
| Cycles a call: each loop (`L1`, `L2`: `nb.py arm` numbers them) x its passes a call | more than 80 % |
| Which instructions of the original no recording ran | never: it prints a LOOK line |

**Read the LOOK lines; they are where a finished native is still wrong.** Code that no recording ran is a case you have only guessed at.
Record more, test it with made-up calls, or refuse it and count the refusals in play. In Table Tennis' `82149CE8` such a case, refused,
was half of all calls on the console.

**Recordings.** At least two sessions, in different matches and modes, and nobody looks at the second one while writing. The recorder
takes calls by chance and some from every caller. A recorder that takes the first call after each pause gets the same one of every
frame.

**When only a changed call differs, ask if the game could make it.** `check` prints which words were changed. A list with a changed address or
a sorted table with a wrong entry is no case of the game's: keep those words (`--keep A-B`) and run again. Do not wave the difference away
without that second run.

**The bench runs the PC form of the native**, and `madd` is not fused on every PC build. `tabletennis_replay` (`nb.py pack`) runs the same calls
through the ARM code inside the Switch build: in Ryujinx for correctness only, on the console for time as well. (Ryujinx's fast FMLS keeps a
NaN's sign where a real processor flips it.) Calls that reach the renderer cannot be replayed.

### 3.7 A native has to be seen to run, and to win

A native that meets a case it does not handle returns false, and the machine copy runs. The result is right, so **no comparison ever shows
it**. Table Tennis' `82341EF0` did this for nearly every call in play and for none in the recordings, because it tested a stale word of the
guest's stack. Without that test the game went from 55.2 to 59.9 fps.

- Never decide by a stack word nobody wrote for this call.
- Refuse only before anything is written, and never a common case.
- **Count the refusals of every native in play.** `tabletennis_native_timing = true` prints them in the 10 s line ("DECLINED n"), and the arguments of
  the first twelve refused calls of each native. For natives in the base's form:
  `python tools/cold_callers.py --nm map.nm --log rex_profile.log --hand app/src/cpu/hot/hand.txt` finds those whose copy still runs.
- **Let the game name the missing case**, from those arguments, and then record exactly that: `tabletennis_capture_if = "r6=82248F00"`. Reading the
  callers by eye found one missing case of `8224C4B0` and overlooked another, set far above a call that several branches jump to.
- **Profile with the natives on.** A function whose native is on and whose copy still has samples is refusing calls.
- **Time it on the console, in one run**: native or copy by chance at each call, or all natives off and on every few seconds
  (`banjo_renut_ab_target`; Table Tennis' number is 900). Two runs of a game differ by more than one native gives. For what a player gets, run
  once with everything on.
- **A native that does not win on the console comes out**, whatever llvm-mca said.
- **Its on/off key must be a constant of the Switch build** (port 2079): a game's own natives go into `app/src/cpu/hot/own_natives.h` by address, with the
  keys `<game>_hand_natives` and `<game>_hand_off`. The start of the log says "the hand natives' keys are fixed in this build: 0 of N off", and N has to be
  the base's 24 and all of the game's. Without that line every native loads and tests its key at each call.
- **The count sees no waiting, in either direction** (Table Tennis, 2026-12-29). A sieve split in two loops took fewer cycles by the count and was
  slower on the Switch (38 -> 42 % of the copy); with the second loop's list asked for ahead it beat both (37 %). A walk over 1,000 objects
  was 27 % by the count and 97 % on the Switch; with the order of the last walk remembered and asked for ahead, 42 %.
- **Time a loop with the natives inside it switched off as well.** If the copy calls the same natives, both sides cost the same and the reading
  says 98 % about nothing. Table Tennis' read 81 % that way; the inner ones timed for themselves, 45 % of a core against 90 %.
- **See that the self-test ran.** Table Tennis' was started by memset's native. That one came out, and the test never began: no line, no error.
  Look for its last line, not for the absence of differences.

### 3.8 Wiring it

- **Its line in `app/src/cpu/hot/hand.txt`**: `<address> [id=] [exact=...] [inexact] [runs] [calls=...]   # evidence`. The evidence is the
  console profile: scene, thread, share, what the samples showed. `exact=`: the registers it leaves as the original does (its result).
  `runs`: it refuses cases that come up in play, so its copy is compiled as code that runs. `calls=`: the guest functions it calls; this
  changes the native's form (`calls_struct` in `tools/localize_native.py`).
- **`inexact`: the guard does not check this native.** The word alone does not keep it from running there: its first test has to be
  `Runs<S>()` (`natives/tabletennis/tabletennis_hand_natives.h`). Every native in a unit of its own needs it, because its stores do not go
  through `S` and the guard cannot undo them. For these the bench and the replay are the only check.
- **The code**, in one of two forms:
  - the base's: `Native(ctx, base, s)` in `namespace banjo::hand::n_<id>`, in `banjo_hand_natives.h`. The guard can check it, the bench
    cannot read it.
  - a unit of its own, as Table Tennis has it: one header a function in `app/src/cpu/hot/natives/`, compiled once
    (`natives/tabletennis/fast/tabletennis_natives.cpp`), and a door that the copies call
    (`tools/native_bench/game/tabletennis_hand_physics.h`, included at the end of `banjo_hand_natives.h`). `python -I
    tools/native_bench/enlist.py ID[=r3] "what it is"` puts a finished one on every list.
- **x27.** Such a unit includes `rex/ppc/fixed_ctx.h` after the precompiled header: on the Switch x27 holds the registers' address, and
  without the header GCC uses x27 and a native that calls the game hands it a wrong context. The PC cannot show that. After every Switch
  build: `python tools/fixed_ctx_check.py app/out/switch/renut --game-code "tt::native::"` (your natives' namespace). Both counts in its
  last line must be 0.
- **Its own hook and key.** The function's line in `localized.txt`, a key in `app/src/cpu/banjo_hot_guest.cpp`, so that it can be turned
  off alone.
- **Then** `tools/post_codegen.py` over a fresh tree (`localize_native.py` alone on a processed tree leaves copies out), the guard on the
  emulator for the base's form, the replay for the other, the console, and a row in the library (`natives/README.md`).

## 4. The order that paid off on SASRT

1. PGO + LTO over the game, the renderer, plume, the SDK runtime and FFmpeg (and, per Blur's finding, the SDK's OBJECT
   libraries too: rexaudio, rexcore, rexfilesystem, rexinput, rexui, with `-fno-lto` on the files that define `--wrap`
   functions).
2. Codegen passes: they apply to every function and every game.
3. Machine copies of the profile's (or the PGO counts') hot set, **in place**, ideas 27 and 30 for any hooked build,
   guard-verified on the emulator.
4. Hand natives for the hot functions of the thread that limits the frame, through the gate (3.1). (On SASRT that was a few
   functions and a small gain. Table Tennis had no PGO and LTO yet; there they took a third off the CPU time of a frame.)
5. After each step: PGO cycle, guard on the emulator, one console race with stack samples, the numbers recorded with the
   noise level stated.

## 5. Checklist for one function

- [ ] In the library already? (`natives_find.py`)
- [ ] Critical thread, or are the cores full? Its share of that thread, and how much of it is its **own** time (3.1).
- [ ] Hot instructions read (`switch_hot_pcs.py`): what will go?
- [ ] Already a copy? If not, copy it first (and measure that alone).
- [ ] The eight answers written down before any code (3.2), the expected cycles among them: half of the copy's or less.
- [ ] Not a lazy conversion (3.0): one sentence says what is done differently.
- [ ] `nb.py judge` says PASS, and every LOOK line has an answer.
- [ ] The Switch's own code replayed: 0 differences (3.6; not possible where the function calls the renderer).
- [ ] Key added; `hand.txt` line with the evidence; reasons recorded for the functions left alone.
- [ ] Post-codegen run, PGO cycle, guard on the emulator (0 repeating differences).
- [ ] Seen to run on the console: refusals counted, no samples left in the copy while the native is on.
- [ ] Faster on the console, native and copy in one run. If not, it comes out.
- [ ] Before/after numbers with the noise stated; a handoff to the base if it is universal.

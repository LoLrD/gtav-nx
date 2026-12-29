# Off by default: what is there, and why it is off

The base ships switches that are off by default although they help somewhere: a fix that one game needs but that
breaks another game's picture, a faster form that is not exact, a speed-up the console measured as slower or as no
gain, a trial the emulator stalls with, or (section 5) an exact fix or accuracy option a port brought from another
port, off at the user's word until a game turns it on. This page sorts them by why they are off. Every table has a **Speed**
column: what is known about the switch's speed, and **Slower** where a console run measured it slower.

**The rule (the user, 2026-11-11):** a key that breaks the graphics of a specific game is OFF in the base by default.
The game that needs it sets it in its own toml (or CMake / environment, as below), after checking its own picture.

How to turn one on:
- a key: `name = true` in the game's toml (the in-run A/B list switches many of them during a run);
- a CMake option: `-DNAME=ON` on a build folder (an existing folder keeps its cached value);
- an environment variable at post-codegen: `NAME=1 python tools/post_codegen.py`, then build.

## 1. Fixes for one game that break another game's picture

Correctness fixes, and one speed-up (port 161's copy runs): off because they break a game the base also serves.

| Key | What it does | Why it is off | Speed | Who turns it on |
|---|---|---|---|---|
| `sasrt_renut_depth_restore` (port 29; port 202) | A depth target bound over EDRAM a 32-bit colour target wrote since takes its words as its depth, as on the console. | It drew Sonic 4's title sky white (S4ep1-nx: its reflection pass draws a resolved depth back as colour into EDRAM the main pass's depth shares); its PC A/B with it off gives the console's picture. Katamari never reaches it | A fix, not a speed-up | sasrt-nx |
| `RENUT_ALPHA_TEST_UNORM8` (define in shader_common.h; port 209) | The alpha test compares the alpha and the reference on the 8-bit grid (rounded times 255). | A picture change for every game with an alpha test; culdcept-nx's models (ALPHAREF 255 against a white vertex colour) needed it on the PC | A fix, not a speed-up | culdcept-nx (1) |
| `blur_renut_wipe_overwritten` (A/B 218, port 76) | vivapinata-nx's EDRAM wipe (a clear through another layout, applied at the wiped target's next resolve) by exact tile spans, and skipped when another view over the same tiles drew or cleared after it. Blur's frame came out black with the old rule. | vivapinata-nx (2026-11-11), against the SDK's emulated GPU: its fade frames at the attract mode's cuts came out 5-8 % white (fog) with it on, 0 % off and on the reference. The case it misses: a clear through another layout at the same EDRAM base that covers every tile of the mask's target. Off = vivapinata-nx's rule (port 77). | A fix, not a speed-up | blur-nx |
| `banjo_renut_replay_inherits` (halo3-nx) | A replayed command buffer draws with the running device plus only what its recording set, as on the console. Off, each recording's whole device is used, and a recording on a device of its own (Halo 3's no-hardware device) has no targets, so its draws are dropped. | vivapinata-nx (2026-11-11): a hard shadow under its title logo with it on (2,378 dark grass pixels at 21 s), 0 off and on the emulated GPU; its mask's normal frames 5-9 % white on, 2.4-5.9 % off (the reference 2.5-5 %). Port 67's set_words fix does not cure it. Off since port 77. | A fix, not a speed-up | halo3-nx, and any game that records on a device of its own |
| `blur_renut_edram_inherit` (A/B 220, port 76) | Before a draw that keeps part of its target (a partial write mask, or blending), the target takes what other views wrote over its EDRAM tiles since (a full-target copy draw; Blur's motion-blurred frames). | vivapinata-nx (2026-11-11), on the console: a band of garbage tiles over the top 960x48 pixels of its title screen (12x3 EDRAM tiles, dark scrambled scene content), at first entry and after every attract fly-through; off, none; the PC (D3D12) shows none either way, so it is the deko3d side (port 76 added the multisampled source's bind there). Off since port 86. | A fix, not a speed-up (it adds a copy draw) | blur-nx |
| `banjo_deko3d_copy_run_barriers` (port 161; off since port 250) | After a Full barrier, no barrier between back-to-back buffer copies (deko3d's copy engine was taken to run them one at a time). Off: a barrier before every copy, as before port 161. | blur-nx (2026-11-21), its console bisect, one Barcelona Oval race each, then release-NRO burst races: with it on, rainbow colour fringes on the car, the mirror and the scenery (the bug's signature) in 4 of 5 races, among them the release NRO as players run it (the installer's GLSL package, a warm DKSH cache: 1 shot of 42 with strong fringes); off, none in 4 of 4, among them two release-NRO burst races of 38 and 42 shots. A dithered, grainy car (the number plate a white blob) is Blur's own dissolve effect, seen with it off too. A player's blur-nx issue reports it in the release (the car blurry, warping, glitching). The NRO's own GLSL package and an empty DKSH cache make it show reliably; the two packages' shaders are the same in logic, so the trigger is timing (shader compiles beside the race), not shader content, and every port is exposed. Why is not known (blur-nx's guess: copies that depend on one another, or on GPU writes since the last Full barrier, are not ordered without the barrier). This is the ghosting port 181 blamed on the texture park | A speed-up, not a fix: fewer gpfifo entries (each Full barrier is 2; fnxf_xiii had 675 copy-kernel draws fenced before and after). Off adds them back; port 157 sends a refused submission again in parts. The frame time with it off is not measured | none here; a game that wants it checks its picture with an empty DKSH cache and its NRO's own GLSL package first |
| `banjo_renut_blend_skip` (banjo_gpu_blend_skip) | Skips blending where it cannot change the pixel. | Off since banjo-nx package 30: it broke the depth of field (with banjo_gpu_bool_spec) and the deko3d renderer's river water in Banjo. | A speed-up (GPU), not measured since | none so far |

## 2. Faster forms that are not exact

Speed-ups that change results, so they are off unless a game has checked them.

| Switch | What it does | Why it is off | Speed |
|---|---|---|---|
| `BANJO_GEN_LR_MOVES_ELIDE`, `BANJO_GEN_NV_SAVES_ELIDE`, `BANJO_GEN_BACK_CHAIN_ELIDE` (CMake) | tools/frame_traffic.py's three stack-frame elisions for all game code: no guest link register moves, no saves of non-volatile registers that are locals, no back-chain stores. | They change the stale data a guest stack frame holds; sa2-nx found a game that reads a frame word it never wrote (characters tinted). | Faster (fewer stores per call) |
| `SASRT_HOT_LR_ELIDE` (CMake, port 74; off since port 84) | The link register's half of those elisions for the 12 bulk machine-copy shards only (sasrt-nx's idea 47). | vivapinata-nx's guard found 8 differences from it: the save elided in one of a copy's forms and not the other (forms in different translation units, only one with the define). Turn it on only after a guard run with it shows 0 differences. | Faster copies (sasrt-nx measured it with its round A batch, not alone) |
| `renut_unlock_rows` (port 1735) | A CPU-written linear texture goes up after an unlock in the rows on its written pages, not whole (a glyph into a font cache of several MB). | Exact only where every writer of a locked texture marks its store cards. The guest's own stores, the CRT hooks (memcpy, memset, memmove), file reads, RtlFillMemoryUlong, resolves read back, memory exports and Katamari's movie hook do. The kernel's in-place decryption (XeCryptRc4, XeCryptAes, XeCryptDes3), the network receives and the XMA decoder do not, and a port's own natives may not: what they wrote would stay behind until the next whole upload. Every 32nd upload by rows it looks for such bytes itself, and ends this way for the run when it finds some ([cards] in the log); pictures until then may be wrong. A game whose log and text are right with it can turn it on | Not measured (a model: a glyph every fifth frame reads 0.008 textures a frame for its uploads, not 0.200) |
| `BANJO_GENERATED_NO_TRAPPING_MATH` (CMake) | -fno-trapping-math on the generated game code. | Not exact (see app/CMakeLists.txt). | Not measured |
| `BANJO_SWITCH_EARLY_RA` (CMake) | Leaves GCC's AArch64 early register allocation pass on. | It miscompiled the XDK's streaming copy in peggle2-nx (large textures came out as garbage on the console only). | GCC's default; no gain measured |
| `renut_format_7e3_rg11b10` (port 75) | Xenos 7e3 targets as 11:11:10 float, half FP16's bytes. | No alpha (the 7e3's two bits read as 1), one mantissa bit less on red and green, two on blue. | Less memory and bandwidth for such targets; sasrt-nx has none to measure |
| `renut_depth_float_no_stencil` (port 75) | Xenos float depth targets (D24FS8) as 32-bit float depth without stencil, half the bytes. | Stencil on those targets then does nothing (Katamari's scene depth is D24FS8 and uses stencil). | Less memory and bandwidth for float depth; not measured |
| `sasrt_texture_long_idle_frames` (port 58; an integer, 0 = off) | Releases host textures no draw bound for N frames. | Known to hang the GPU on the Switch (sasrt-nx, 1800). | A memory saver, not a speed-up |
| `vivapinata_depth_resolve_skip_unread` (port 115; A/B 156) | A multisampled depth resolve into a destination nothing has read yet is not drawn; the first read of it draws the one left out and every later one. | NOT exact in principle: when the target changed between the resolve left out and the first read, that one read sees the newer depth. Viva Pinata samples its copies, so it found nothing to skip there; for a game that really leaves depth resolves unread. (Viva's "[trace] sample resolved" line prints only for GPU-written textures, so it misses depth resolve destinations: not a test for "nobody reads this") | Not measured |
| `audio_switch_pump_pairs` (port 135; blur-nx's M-43) | The Switch audio pump asks the title for two frames back to back every 10.7 ms, the second rendered with the first's state still in the caches. | +5.3 ms of audio latency and the title's parameter updates every 10.7 ms instead of 5.3: a latency choice per game (blur-nx's user took it). | blur-nx's console: +3.5 % fps alone, +0.6 % on top of its stereo mixing |
| `banjo_xma_frame_cache_hash_only` (port 139; blur-nx's near-exact #12) | XMA frame cache nodes matched on their 64-bit key (two CRC32C streams of the packet and the previous one), the format and the sizes, without comparing the packets' bytes. | NOT exact: a key collision (about 2^-64 a lookup) would answer another frame's samples; the cache's report counts the collisions the byte compare finds (0 in blur-nx). | Not measured apart |
| `BLUR_LOCALIZE_ABI_TRUST=1` (environment at post-codegen, port 150; blur-nx's #232) | The machine copies take the PowerPC ABI's non-volatile registers (r14-r31, f14-f31, v14-v31, v64-v127, cr2-cr4) as a real call left them, without reloading them. | Near-exact: a callee that breaks the ABI (hand-written assembly) is the case it changes; off as every near-exact switch (port 140). | Part of Blur's codegen batches (+10 % with the binds), not measured alone |
| `BLUR_NEAR_EXACT` (CMake, port 140; blur-nx's near-exact switches; `BLUR_NX_ONLY`, `BLUR_NX_SKIP`) | REX_NX_SNAN_PASS (#1), REX_NX_DIV_NO_CHECK (#17), REX_NX_FCMP_NO_UN (#41), REX_NX_XER_SO_ZERO (#5), REX_NX_NO_TRAPS (#19: a trap only logs); REX_NX_FCTI_NO_NAN (#2) and REX_NX_VMINMAX_FAST (#42) only by `BLUR_NX_ONLY`. | NOT exact in rare cases, which differ per game: the PC census (`banjo_diag_runtime_census`, the "[census] near-exact" lines) counts each. blur-nx's took #2 (NaN conversions, 80 a second) and #42 (4 % of vector max/min lanes differ) out. A compile-time switch: retrain the PGO profile. | blur-nx's console: part of its +5.6 % (27.88 against 26.39 fps) with its other pieces |

(Port 72's VMX estimates and fused multiply-add are not exact either, but are ON at the user's word: within 1-3 ulp of
the exact forms, no further from the 360 than before; sasrt-nx's race with them and a fresh profile was +2.4 % fps.
`SASRT_VMX_FAST_ESTIMATES=OFF` / `SASRT_VMX_FUSED_MADD=OFF` give the exact forms. sasrt-nx's idea 46, building
write-once globals into the machine copies, is not in the base at all: sasrt-nx found it unsound.)

CG-13, `BLUR_FPCR_ONE_MODE` (CMake, port 123, blur-nx's), is not exact either, and is **ON in the Switch build** since
port 133 at the user's word ("it's universal big CPU benefit"); the PC build keeps it OFF. It runs all guest float
code in the host's flush mode: no `msr fpcr` between VMX and scalar code (Katamari's game code switches about 1.2
million times a second), and the any-mode helpers as the plain operations. A scalar operation that meets or makes a
denormal then gives zero, where the Xenon's scalar FPU keeps it (its VMX flushes as before). The PC build, whose mode
still switches, counts those results: `tools/cg13_census.ps1` runs it with `banjo_diag_runtime_census` and gives a
verdict, with the sites when there are any (tools/census_sites.py --denormal). Katamari: 0 in every window. Blur: two
thirds in job-queue code whose results the VMX flushes anyway, no visible or audible difference in four races;
blur-nx's console +4.6 % fps (21.13 -> 22.10, ABBA), CPU 155 -> 147 ms a frame. A game whose census shows a site that
matters (a division or normalisation of the value, a guard against zero, a replay's simulation) builds its Switch
folder with `-DBLUR_FPCR_ONE_MODE=OFF`. A compile-time switch: a PGO profile is trained with the setting it ships with.

### 2a. How to check them on a game

One PC run counts what most of these forms would change in a game. The counters are in the PC build only
(`REX_DIET_CENSUS_ON`; the Switch build compiles them out, so neither the console nor Ryujinx can count). The PC build
keeps CG-13 off, so the float mode still switches there and each switch can be checked.

1. Build the PC folder as usual (`tools\build_pc.bat`). `tools/cg13_census.ps1` refuses a folder configured with
   `BLUR_FPCR_ONE_MODE=ON`.
2. Play gameplay with the census on, not only menus. In Ridge Racer 6 every denormal came in the race. Either
   `powershell -File tools\cg13_census.ps1 -Seconds 420 -Script "<the game's input script>"` (or `-Visible` to play it
   by hand), or the game's own scripted run with `--banjo_diag_runtime_census=true` added, then
   `tools\cg13_census.ps1 -Log out\pc_runs\<run>\<run>.log` for the verdict.
3. Read the log's `[census]` lines (each 10 s; the near-exact ones are cumulative, so the last one counts the run):
   - **CG-13** (`[census] CG-13 (one flush mode)`): the verdict and, when a window met a denormal, the sites by
     function and line (`tools/census_sites.py --denormal`). `banjo::FormsSelfCheck`'s sites are its own deliberate
     ones at start-up. For each game site, look at what is done with the small value. A value that only decays, or goes
     on into VMX code (the 360's VMX flushes it anyway), is harmless. A division, a normalisation, a comparison with
     zero or a replay's simulation is not. If one matters, build the Switch folder with `-DBLUR_FPCR_ONE_MODE=OFF` and
     train its PGO profile again.
   - **Blur's near-exact switches** (`[census] near-exact (cumulative)`): #1 signalling NaNs at float copy stores, #2
     NaNs into float-to-integer conversions, #17 divisions by zero and INT_MIN / -1, #41 float compares with a NaN, #42
     vector max/min lanes that would differ, #5 compares copying XER[SO] = 1. 0 for an item means `BLUR_NEAR_EXACT`
     (or `BLUR_NX_ONLY` for #2 and #42) would change nothing the run played.
   - **fp_sign_ops' condition** (`[census] FPSCR rounding mode written by the guest`): `tools/fp_sign_ops.py`
     (`BANJO_GEN_FP_SIGN_OPS`, ON) is exact only while "up or down" stays 0. A negation the compiler folds into the
     arithmetic next to it is exact in round-to-nearest and toward-zero, not in round-up or round-down. If the count is
     above 0, find what runs while that mode is set, or build with `-DBANJO_GEN_FP_SIGN_OPS=OFF` (the integer forms
     back, `REX_FP_SIGN_INTEGER`; no new code generation needed).
   - `[census] near-exact #32`: the words guest compare-and-swaps wrote, and how many were written by one thread only.

Not counted by anything yet:
- **Port 72's VMX estimates and fused multiply-add** (`SASRT_VMX_FAST_ESTIMATES`, `SASRT_VMX_FUSED_MADD`): AArch64
  only, and the PC computes the exact forms, so no PC run sees a difference. What is known: sasrt-nx's console fuzz
  (64 M lanes each) put vrsqrtefp within 3 ulp and vrefp within 1 ulp of exact, and the fused forms differ in 2.4 %
  of lanes (one rounding, as the 360's own vmaddfp; the 360's own estimates are good to about 1/4096). A game's
  exposure can be counted statically: each generated statement carries its guest instruction as a comment (`// vrefp`,
  `// vrsqrtefp`, `// vlogefp`, `// vexptefp`, `// vmaddfp`, `// vnmsubfp`, and their 128 forms) in
  `app/generated/*.cpp`.
- **#232 (`BLUR_LOCALIZE_ABI_TRUST`), the stack-frame elisions, `SASRT_HOT_LR_ELIDE`, -fno-trapping-math and early
  register allocation:** no census. For the machine copies' forms a guard run compares them with the generated
  functions (`SASRT_HOT_GUARD_FORMS`, docs/building.md).

Ridge Racer 6 (rr6-nx, 2026-11-22; Lakeshore Drive, about 170 s of race): CG-13 0 denormals in the menus. In the race at
most 2,765 of about 320,000 FPU-mode regions a second (0.85 %), 0 any-mode cold paths. 92 % of them were tiny rotation
angles going into a sin / cos rotation builder whose matrices are multiplied in VMX code, so CG-13 stays on. Every
near-exact item 0 (#42: 0 of 18,460). Rounding up or down written 25 times during the menus and the race load (none in
the race), through the C runtime's float control from math-library code: fp_sign_ops' condition is not met, and what
runs in those windows has not been traced yet (at most an ulp, in a few library calls). Its code has the VMX estimates
and fused multiply-adds in 82 functions.

## 3. Speed-ups the console measured

All exact. Off because they did not pay on the console, not because they break anything. A game whose frames are
different may measure them again.

### 3a. Slower on the console

| Key | What it does | Speed |
|---|---|---|
| `pacman_vblank_display_sync` (port 97) | The display's refresh starts the game's frames (pacman-nx's, from futari-nx): the game waits at its Swap for the refresh, so frames do not queue up behind each other. Needs `banjo_display_sync`. | **Slower in a game under the refresh rate:** blur-nx's 4-core console races (2026-11-12, 240 s each): 17.67 fps with it, 20.83 without (+18 %), input -> present 60.7 -> 60.4 ms (no latency cost); its Game Master waited in the pacing wait for 13-16 % of its samples (frames held to whole refreshes: 3 or 4, 20 or 15 fps), 1.4 % without. It fixed pacman-nx's input lag at its full frame rate: pacman-nx turns it on in its toml (2026-11-12, the user's call) |
| `banjo_renut_shadow_sort` | Depth-only draws of a recorded command buffer replayed sorted by shader. | **Slower:** render thread +1.1 ms, GPU +0.65 ms a frame (banjo-nx's console run of 2026-10-27) |
| `banjo_renut_replay_lookahead` | The next replayed op's lookups prefetched while a draw is drawn. | **Slower:** render thread +2.15 ms a frame (2026-10-27) |
| `banjo_renut_replay_stream_shaders` | The shader memo's sets prefetched two ops ahead instead of one. | **Slower:** +0.7 ms a frame, 4 of 5 periods worse (run c4, 2026-10-27) |
| `banjo_renut_texture_slot_skip` | A draw that changes some texture slots keeps the others without a full FillTextures. | **Slower:** render thread +0.64 ms a frame (night_final, 2026-10-28) |
| `sasrt_gpu_tiled_cache` (A/B 102) | Maxwell's tiled caching (binning), which NVN uses and deko3d leaves off. | **Slower:** +3.96 ms of GPU a frame in vivapinata-nx's garden (19.0 -> 17.7 fps, in-run A/B, run c7, 2026-11-12; its per-item GPU times read faster, but binning moves the work past their timestamps: the frame rate is the measure); sasrt-nx found it no better in its race. The picture was not judged tw2de_nx runs it on: its console, prologue 23.7-23.8 -> 24.9-25.2 fps, GPU 40.4 -> 35.8-36.8 ms a frame (its RGBA16F and 64-bit depth passes are bandwidth bound); kept off here by these two measurements (port 145, 2026-11-16); N&B: GPU +12.5 % a draw (banjo-nx's console c44, 9 of 9 pairs) SSASR (2026-12-01, its console, Seaside Hill handheld, batch 2's six-target A/B, races 1-6): no gain, slower if anything (paired windows +0.20 ms a frame, median +0.50; whole run -0.39 against all the on frames). |
| `banjo_deko3d_command_stage_float` (port 251, A/B 189) | The command stage and the warm helper float on cores 1-3 instead of the system core. | **Slower:** render thread -1.5 % but all threads' CPU +2.5 % and fps -3.3 % (N&B, banjo-nx's console c44: the game's threads lose time on cores 1-2) |
| `banjo_deko3d_command_stage_stream_ahead` (port 251, A/B 188; 0 = off) | The command stage prefetches its stream's lines ahead. | **Slower:** GPU +0.4 %, no render-thread gain (N&B, c44) |
| `banjo_deko3d_cached_commands` (port 251, A/B 173 without the stage) | Command memory CPU-cached and cleaned at each list's end by the render thread. | **Slower** where the render thread sets the frame rate: render thread +0.1 % and +0.9 % a draw, GPU -1 % (N&B c36, c39); with the stage, banjo_deko3d_cached_commands_with_stage (on) does it |
| `banjo_deko3d_kick_submit` (port 251, A/B 179; off on the Switch) | Lists ended and submitted at the game's kicks. | **Slower:** render thread +1.7 % a draw, fps -2.3 % (N&B, c44); a latency trade: sasrt-nx keeps them on in its settings |
| `banjo_renut_replay_shader_behind`, `banjo_renut_replay_copy_prefetch`, `banjo_renut_replay_card_prefetch`, `banjo_renut_replay_object_prefetch` (port 251, A/Bs 174-178, 181) | Render-thread prefetch groups (prefetches only). | The ones banjo-nx's in-run A/Bs measured as costing are off (N&B, 2026-11-21) |
| `ssasr_gpu_preshader` (port 478, A/B 334, constant 1406) and `ssasr_gpu_preshader_rcp` (port 478, A/B 336, constant 1408); off since port 532 | A pixel shader's uniform-only arithmetic (adds, compares, conversions, floors; with the second set, reciprocals and min / max by the GPU's own model) made once a draw on the CPU (PushPreshaderLocked) and pushed into pixel registers 257-271, instead of at every pixel. Exact (same pixels). The second set's reciprocal model (2^23 significands, a 32 MB readback at start) is made only with it on. | **Slower on the render thread**, for GPU time: they move GPU work onto the render thread. PGR3's console (2026-12-03): the first set, con97, no GPU time saved and the render thread +1.5 ms a frame; the second set on the grid, the render thread +0.51 ms a frame (the race, con107, to confirm). A GPU-bound port whose render thread has room may turn them on in its own toml and measure. A port whose DKSH cache was built with them on compiles those pipelines again (1406 / 1408 are in the variant key) until it records its pipelines and rebuilds the cache. |
| `ssasr_gpu_fetch_scale_spec` (port 461's, A/B 307, constants 1350-1355) and `ssasr_gpu_texel_step_size` (port 478's, A/B 332, constants 1401 / 1402 / 1404); off since port 545 | Fetch constants 0-15's texture scale codes, and a scaled texture's texel step size, as the draw's constants, so the shaders' seven-way select and size round trip fold. Exact (same pixels). | **Slower on the console** for PGR3: in-run A/B pairs against two no-op controls (2026-12-03), on the start grid off minus on = render -0.31 / -0.24 ms and GPU -0.76 / -0.80 ms a frame; in a race, no gain either way. sasrt_gpu_one_x still folds the codes at 1x. A port that measured a gain turns them on in its own toml (with a DKSH cache recorded so). |
| `renut_immediate_packet_keys` (port 656, pgr4-nx) | Host-packet keys for the delta chain's immediate draws (with `banjo_renut_host_packets`). | **Slower:** +7.5 % a draw with host packets on (pgr4-nx, in-run A/B 478); on in pgr4-nx |
| `renut_spec_keeps` (port 644, pgr4-nx) | The spec answers of the last 9 states kept and taken again. | **Slower:** +3.4 % a draw, by pointer +5.0 % (pgr4-nx, A/B 491) |
| `renut_mesh_next_prefetch` (port 651, pgr4-nx) | The mesh objects of the next two mesh draws fetched ahead. | **Slower:** +1.0 % (pgr4-nx, A/B 507) |
| `renut_cold_start_us` (port 1562, A/B 657; 0 = off, 1000 measured); off since port 1592 | The render thread asks for its own code, switches and stack in one burst after a wait of a millisecond. | **No gain:** the render thread -0.014 +- 0.019 ms a frame, main and all threads unchanged (Katamari's hub, 2026-12-27, the log's own time taken out by a fit) |
| `renut_frame_objects_ahead` (port 1563, A/B 658; 0 = off, 12 measured); off since port 1592 | The records a frame's draws use are asked for in the last frame's order. | **No gain:** the render thread +0.026 +- 0.020 ms a frame, main and all threads unchanged (same run) |
| `renut_stage_cold_start` and `renut_stage_objects_ahead` (port 1564, A/B 659; 0 = off, 8 measured); off since port 1584 | The command stage's thread asks for its own code, switches and stack in one burst after a long wait, and for a frame's targets ahead. | **Slower:** the stage's thread +0.010 ms a frame (+3 %), 26 of 41 pairs dearer, 2 cheaper; main and all threads unchanged (Katamari's hub, 2026-12-27) |
| `renut_texture_epoch_prefetch` (port 645, pgr4-nx) | FillTextures' first pass prefetches the texture epoch buckets. | **Slower:** +3.7 % (pgr4-nx, A/B 508) |
| `renut_ring_backlog_cap` (port 650, pgr4-nx) | The game thread kept within N items of the render thread (0: off). | **Slower:** render thread -3.2 % but -0.9 fps (pgr4-nx, A/B 518) |
| `renut_upload_clean_evict` (port 650, pgr4-nx) | The published upload lines dropped from the caches. | **Slower:** +0.7 %, -0.4 fps (pgr4-nx, A/B 521) |
| `renut_fetch_cache_small_only` (port 648, pgr4-nx) | Fetch ranges over 512 KB not tried in the fetch cache. | **Slower:** +5.6 % (pgr4-nx, A/B 522) |
| `renut_es_last_entry` (port 656, pgr4-nx) | The EDRAM stencil's note by its kept map entry (moot since port 638's array). | **Slower:** +2.8 % (pgr4-nx, A/B 524) |
| `renut_kick_copies_off_thread` (port 650, pgr4-nx) | A kick's fetch copies made by a helper on the stage's core. | **Slower:** +0.7 %, -1.1 fps (pgr4-nx, A/B 526: memcpy-type work on another core costs the same in the shared L2) |
| `renut_resolve_clear_joins` (port 797, A/B 622) | With port 796's held clears, the clears of a tiled frame's strips side by side made as one clear of their union. The same pixels. | **Slower:** GPU +0.2 ms a frame (20.68 against 20.47 ms; Beautiful Katamari at 4x MSAA, in-run A/B, 2026-12-17) |

### 3b. No gain on the console

| Key | What it does | Speed |
|---|---|---|
| `renut_reset_guard_patience` (part of port 1560, A/B 656) | A page the reset guard found written four times in a row is watched at every eighth run only. | The game's main thread +0.018 ms a frame (higher in 3 of 4 pairs), mean +0.031 +- 0.029 (Katamari's hub, C74_AB, 2026-12-27). Port 1560's list proof took its work away: 6.8 armings a run became 2.0 (counted), and a page left alone is looked at whole |
| `banjo_renut_replay_record_prefetch` | The replay prefetches the next op's shader and declaration records. | Neutral: -0.21 ms a frame, within the noise (night_gpu5) |
| `banjo_renut_host_packets` | A replayed draw's derived state kept by its device state and reused. | Neutral: -0.54 ms and +0.45 ms in two runs (night_gpu5) |
| `banjo_renut_merge_draws` | Consecutive draws that change nothing merged into one host draw. | No effect: Nuts & Bolts has no such draws (the census) |
| `banjo_renut_inline_line_compare` | An older compare of the pushed shared constants. | No effect since 2026-10-23 (the mask compare replaced it); before that it was **slower**: PushSharedConstants 2.7 -> 4.9 % of the render thread (36q) |
| `switch_thread_priorities`, `switch_thread_cores` (port 109; empty) | A host priority or core mask for a thread by its name's prefix, set when the thread names itself (`"Game Master=0x3A,JQ Worker 0=0x3A"`; masks `NAME=0xC`). A raised thread is not time-sliced with the game's other threads at 0x3B. | No gain in blur-nx: Game Master and JQ0-2 at 0x3A, 23.47 fps against 23.84 (its four cores full, 377-394 % of 400: the frame follows the CPU); a switch for other games' A/Bs (2026-11-12) |
| `sasrt_gpu_lazy_depth_resolve` (A/B 104) | A written compressed depth target decompressed right before something reads it, not each time it leaves the bind point. | No difference: GPU 56.24-56.29 ms on against 56.23-56.29 off (vivapinata-nx's garden, run c7, 2026-11-12) SSASR (2026-12-01, the same run): no difference (paired -0.25, median +0.02; whole run -0.58, the control target's own swing 0.6). |
| `rr6_frames_ahead = 2` (port 138; blur-nx's #37) | The game may run two frames ahead of the render thread instead of one. | No gain in blur-nx: 27.52 against 27.54 fps (its console, 2026-11-13) |
| `audio_switch_pump_frames` (port 152; blur-nx's #196; 0 = off) | 1-4 audio frames back to back per pump tick (port 135's pairs widened); each frame past the first adds 5.3 ms of latency. | No gain in blur-nx at 3 |
| `thread_semaphore_address_wait` (port 148; blur-nx's audit #10) | A thread blocked on a guest semaphore sleeps on an address, as an event's does (port 65), and a release hands each unit to a blocked thread first. | No gain in blur-nx: 30.47 fps against 30.55 with the batch's others on (one race) |
| `thread_event_spin` (port 148; blur-nx's audit #13; 0 = off) | A wait on an unsignalled event watches it this many CPU yields before it blocks. | Noise in blur-nx: 30.66 fps at 200 against 30.55 (one race); it trades CPU time |
| `switch_yield_wake_on_progress` (port 139; blur-nx's #34) | The yield backoff's sleep ends early when the title reports progress (`RexProgressBump`, a hook the title must call). | No gain in blur-nx: 27.73 against 27.63 fps over 6 races each, within the noise |
| `banjo_renut_texture_park` (port 168; off since port 181) | Keeps a replaced texture (up to 64, 96 MB) and gives its image back when the same address asks for the same layout and content hash: no upload again. | No gain in Blur (0 take-backs from boot to 60 s of racing, its console, 2026-11-18) or Katamari (no "[park]" line). The artifact once blamed on it (ghosting, colour fringes and grain) was port 161's `banjo_deko3d_copy_run_barriers` (Blur's bisect of 2026-11-21; off since port 250, section 1); the park was off in those builds. A game that uploads again textures it had turns it on (fnxf_xiii: 35 uploads of 36.7 MB in one frame) |
| `ssasr_ui_depth_partial` (port 462; A/B 319) | The UI depth target filled from the scene's depth only where the draws after the composite test or write it, not all of it at the first such draw. | No gain in ssasr-nx: its HUD's depth draws cover 98 % of the target (2026-12-01) |
| `banjo_deko3d_uam_pressure` (port 163) | uam's register pressure passes (another DKSH cache file). | No gain in Blur (its console, uncapped Barcelona, its shader cache filled): 30.63 and 31.16 fps against 31.19 without, GPU 29.84 and 29.21 ms a frame against 28.94 |
| `renut_texture_check_ahead` (port 645, pgr4-nx) | The texture content checks' order kept, the next one's lines prefetched. | No gain: +0.6 % (pgr4-nx, A/B 513) |
| `renut_ring_prefetch_whole_delta` (port 650, pgr4-nx) | The next draw's whole capture delta prefetched. | No gain: +0.2 % (pgr4-nx, A/B 519) |
| `renut_capture_give_readonly` (port 650, pgr4-nx) | The render thread's capture give-back writes nothing into it. | No gain: +1.0 % (pgr4-nx, A/B 520) |
| `renut_chunk_vertex_streams` (port 651, pgr4-nx) | A base-vertex draw's whole copies bound at their chunk. | No gain: +0.5 % (pgr4-nx, A/B 527) |
| `renut_chain_resume` (port 653, pgr4-nx) | The delta chain resumed after whole copies. | No gain: +0.84 % (pgr4-nx, A/B 541) |
| `renut_step_inputs_kept` (port 662, pgr4-nx) | The texel step words kept by their inputs. | No gain: +0.17 % (pgr4-nx, A/B 551) |
| `renut_memo_bind_gen` (port 661, pgr4-nx) | The texture memo's epochs by the binding generation. | No gain: +0.12 % (pgr4-nx, A/B 552) |
| `renut_handover_cover_quads` (port 1537; off since port 1539) | The proof that a draw covers its whole target also takes two to eight quads side by side and a stencil test that always passes. | No gain in Beautiful Katamari (hub, 4x, 40 pairs, A/B 635): GPU +0.02 ms, main thread +0.01 ms (dearer in 21 pairs of 28), all threads +0.10 ms (22 of 30). The copy it is for was never exchanged there; port 1539's line names the reason |
| `renut_copy_shared_image` (port 1535; off since port 1539) | A full-screen pass that only copies a texture over its target texel for texel exchanges the images instead of being drawn. | Has not acted in any game on the console yet (Beautiful Katamari's copy is drawn as five quads, which only the key above reads), and with it on such a draw always goes the full way |

## 4. Trials: off until tried on the console, or because the emulator stalls with them

| Key | What it does | Why it is off | Speed |
|---|---|---|---|
| CMake `RENUT_HAND_B16_NEON` (port 909, T4) | Katamari's hand natives move 16 bytes through a NEON q register, not an inline memcpy. | Not shown faster: plain builds +2.5 % / +1.4 % main (layout), in-run A/B 662 -5.4 % / +0.7 % (two light runs); try again with `RENUT_HAND_B16_AB` on busy scenes | Beautiful Katamari |
| `vivapinata_shader_noearly` (port 95; A/B 151) | Renut's early alpha test skipped (constant 976 = 0, GLSL pass noearly): a quad the early test would discard is discarded by the shader's own alpha test instead. The same pixels. | **Per game:** it pays where the shader after the test is short; with long bodies and many quads killed early it is slower. Each game measures A/B 151 on the console and lists its slower shaders in tools/noearly_keep.txt (2026-11-12). | vivapinata-nx's garden: -1.66 ms a frame with its keep list (39.45 -> 37.78, run c24, A/B 151, stock clocks; its first run, c18, -1.30 ms, had the A/B numbered 91, whose off half also switched sasrt_gpu_precise_depth_resolve off); two of its shaders +0.28 and +0.06 ms without the test (they keep it) SSASR (2026-12-01): +0.08 ms a frame alone (A/B 151 by itself, three races: +0.40, +0.02, -0.19; paired windows median slower), no gain; 1A491BCB40E63231 -0.06 ms without the test, C9626FD645748341 +0.03. |
| `audio_xma_kick_without_lock` (port 120) | An XMA kick (XMAEnableContext) sets the context's flag without its lock, so the game's audio thread does not wait for a decode in progress; the decoder takes the kick with one exchange, a kick racing a clear keeps its bit. The same frames in the same order. | Sent off by blur-nx (its user had it compared both ways); a console trial per game. | blur-nx's console: +5.9 % fps in its race (locked 18.52 / 18.15, lock-free 19.36 / 19.48, the same NRO in ABBA order; Renut's wall-clock 10 s lines), the decoder's mutex unlock 0.6 ms a frame before |
| `BLUR_LOCALIZE_PROMOTED_MEMBERS=1` (environment at post-codegen; port 136, blur-nx's M-25) | Promoted indirect-call targets allowed into the machine copies' closures. | Parked by blur-nx: with it on its guarded PC boots hung, and copies of promoted targets wrote back r12 where the original leaves it (harmless by the ABI, but the guard flags it). | Not measured |
| `audio_xma_kick_wake_idle_only` (port 139; blur-nx's #65) | An XMA kick signals the decoder's worker only when it waits (a seq_cst handshake; the worker checks for pending work again before it waits). | Not measured on a console yet. | Fewer wake-ups of the worker |
| `switch_yield_spin` (port 139; blur-nx's #26; 0 = off) | The first `switch_yield_spin_first` yields of a quick run spin this many `yield` instructions instead of a kernel sleep. | Timing only; not measured on a console yet. | Fewer kernel calls on yield-heavy threads |
| `banjo_renut_ring_spin_us` (port 249; banjo-nx's experiment #58; 0 = off) | With the ring empty, Renut's render thread looks again for up to this many microseconds (a `yield` between looks) before it sleeps. | Spends the render thread's core while it looks; not measured on a console (banjo-nx left it off). | A push in that time skips the kernel's sleep and wake (tens of microseconds each way) |
| `memory_trail_step` (port 1847; 0 = off) | The memory predictor's trail helper follows this many entries, asks for their lines and goes on, instead of following all of them first. | Dearer on the console than the plain form. | Beautiful Katamari's hub, in-run A/B 678 with the key at 16, 29 pairs: all threads +0.23 +- 0.08 ms a frame, the main thread the same. | Nobody |
| `memory_trail_ahead_by_clock` (port 1851) | On a core faster than 1020 MHz the trail's helper asks as many more visits ahead, twice at the most. | Dearer on the console; the replay had promised 3 to 5 % of the main thread. | Beautiful Katamari at 1963 MHz, in-run A/B 689: the hub +0.118 +- 0.048 ms a frame over all threads, the levels +2.1 +- 1.5 %. At 1020 MHz it does nothing. | Nobody |
| `renut_spec_table_two_ways` (port 1826) | A state whose slot in the table of specialisation answers is another state's looks at the slot beside it too. | On the console it costs the render thread more than it saves. | Beautiful Katamari's hub, in-run A/B 1245, 5, 20 and 20 pairs: +0.022 +- 0.011, +0.003 +- 0.003, +0.016 +- 0.006 ms of the render thread a frame. | A game with many more states in a frame than the table has slots (256), after a measurement |
| `memory_trail_quick_us` (port 1849; 0 = off) | The memory predictor's trail helper sleeps this many microseconds after a look that found visits, instead of `memory_trail_look_us` (100). | More wake-ups for fresher news of where the game is: only a console can say which weighs more (in-run A/B 679, with the key at 50). | Beautiful Katamari, a model from recordings of level play: the main thread -2 %, the drawing thread -3 to -4 %, the helper about +0.1 ms a frame |
| `memory_helpers_busy_pct` (port 1846; 0 = off) | The memory predictor's two helper threads stand still while all the game's threads together use less than this many per cent of one core. | It trades one for the other: less CPU over all threads, a little more on the game's own, in scenes that have time to spare. Not measured on a console yet (in-run A/B 677, with the key at 60). | Beautiful Katamari, a model from console profiles: all threads -4 to -8 % a frame, the main thread +4 to +8 % of its own, in scenes below the mark; busy scenes as before |
| `banjo_display_sync` | A thread follows the display's vsync; the frame limiter releases frames on it. | In Ryujinx every run with it stalled or hung (banjo-nx runs 65, 67, 68); for a console trial. | A latency change; not measured on the console |
| `banjo_renut_core_layout` | Pins the drawing thread to core 0 and the other game threads to cores 1-2 at the first Swap. | Hung the first Swap in Ryujinx in 4 of 12 runs (re-masking running threads). Port 103 (dishonored-nx's, sa2-nx's) applies the layout from each thread at its own next wait instead, the cause of those hangs: 3 of 3 Ryujinx runs passed the first Swap since; off until a console trial. | Faster in sa2-nx: render thread 12.5 -> 11.5 ms, game thread 17.6 -> 17.3 ms |
| `banjo_renut_deferred_chain` | Begin*Vertices draws join the snapshot delta chain instead of a whole device copy. | The chain is one for every device; a game drawing on two devices from two threads gets a delta on the wrong device (emulator hangs in 4 of 8 runs). | Less copying; not measured since |
| `banjo_deko3d_eager_kicks`, `banjo_deko3d_latency_trim` | Input-latency A/Bs: the frame sent to the GPU in more, earlier parts; the render thread waits for the GPU to trim its queue. | Latency trials, per game. | Lower input latency is the aim; frame time may rise |
| `banjo_deko3d_skin_once`, `banjo_deko3d_light_branch`, `banjo_deko3d_gpr32` | GPU A/Bs of Banjo's fur and lit shaders: skinning once a frame, per-light branches, a 32-register cap. | The same pixels; whether faster is the console's to say (their configs/*_on.toml). Light branch and gpr32 act only on the pixel shaders Banjo's lists name (tools/lightbranch_shaders.txt, tools/gpr32_shaders.txt): in another game they change no shader, so they are no A/B targets there (vivapinata-nx, 2026-11-12: its in-run A/B halves of them ran at 2 fps, every pipeline looked up again as the variant key changed). | Not measured on the console |
| `banjo_gpu_zcull_greater` | Asks the driver for ZCULL in the GREATER direction (reversed depth). | A console trial; the picture should be the same. It acts only on the Mesa/NVK path (setenv NVK_ZCULL for banjo-nx's patched NVK); on deko3d it does nothing, and nothing is needed there: dkCmdBufClearDepthStencil writes SET_ZCULL_DIR_FORMAT itself (method 0x36F), GREATER when the depth clear value is under 0.5 and LESS otherwise, so a reversed-depth game that clears depth to 0 already culls in its direction (vivapinata-nx, from libdeko3d.a's disassembly, 2026-11-12). | Not measured |
| `sasrt_dynamic_docked_start_top` (port 272) | A game started docked begins dynamic resolution at the docked range's top, not 720, so the climb does not leave the GPU region's free space in pieces. | On in sasrt-nx 1.0.1, where it does nothing (its docked range ends at 720); its one docked test (start at 1080) dropped to 720/756 and flip-flopped. For a game whose docked range tops out above 720. | A memory layout change, not a speed-up |
| CMake `REX_THREADING_HORIZON_WAITS` (port 400; sleeping-dogs-nx) | sleeping-dogs-nx's threading file instead of the base's: address waits for WaitMultiple and the alertable sleep, blocking locks for timed waits, WaitAll in address order, lock-free WaitAny checks. The same results by design. | Measured only as part of Sleeping Dogs' whole v1.0.2 round; a build option, so an ABBA needs two builds. | Sleeping Dogs' round: 22.6 -> 31.4 fps, not this alone |
| `kernel_handle_lookup_striped` (port 401; sleeping-dogs-nx) | Handle lookups without the table's lock (8 reader stripes, writers wait for them, bounded). The same lookups. | Not measured alone; the writers pay a wait. | Fewer lock round trips per handle lookup |
| `kernel_critsec_direct_futex` (port 402; sleeping-dogs-nx) | A contended guest critical section waits and wakes on Horizon's address wait, not a kernel event object. | Not measured alone; Switch only. | One syscall each way instead of the kernel event's path |
| `thread_mutant_acquire_fast` (port 403; tekken6-nx) | A free or own mutant taken with one compare-and-swap. The same ownership (tools/tests/mutant_fast_test.cpp). | Measured in Tekken 6 only. | Tekken 6's console: 0.7 -> 0.09 ms a frame; the host test 29.8 -> 11.5 ns a lock and release |
| `thread_event_pulse_exact` (port 404; tekken6-nx) | PulseEvent and SignalObjectAndWait as on the 360, strict grants on every event (tools/tests/pulse_event_test.cpp). | A semantic change for every event (who a Set releases; a grant wakes every blocked thread when more than one waits); needs the address wait. | A fix for condition variables built on events (Tekken 6's deadlock); with several waiters more wake-ups. kanelynch-nx (its toml, on): the old pulse 16.3 % -> 1.1 % of its fight's main thread, nothing stuck. Tried on in the base (2026-12-08, port 611, not taken: the user's "Leave it off"): Beautiful Katamari, which never pulses, ran its 3D save screen at 49-55 fps in Ryujinx with it on against 60 off, twice, its CPU lower (97 % against 113 % of 400): the strict grants hand a Set's release to the earlier waiter (the off run's 31 a second to a later one: 0), so its threads waited more. Per game, not in the base |

## 5. tw2de_nx's fixes and accuracy options, off at the user's word

Ports 143-147 (2026-11-16) took these from tw2de_nx (recomp-nx's The Witcher 2 port, which grew from banjo-nx through
the FINAL FANTASY XIII ports). The user: "Do 1, 2, 3 make sure its off by default though", then "can you port the speed
ups as on by default": its speed-ups are on (docs/ultimate-fixes.md, rows 143-147), its fixes and accuracy options
below are off until a game turns one on and checks itself. Most are exact (the 360's results, found by tw2de_nx with
Xenia's hardware-recorded instruction tests or in its games). A codegen key goes in the game's codegen toml; a CMake
switch needs a rebuild (and a fresh PGO profile).

| Switch | What it does | Why it is off | Speed |
|---|---|---|---|
| `kernel_u64_args_whole` (port 143) | An export's 64-bit integer argument read whole. | Exact; off at the user's word (the base passes only the low word: XamFormatDateString / XamFormatTimeString's FILETIME, XamNotifyCreateListener's mask, an XUID). | None |
| `xam_swap_disc_signal` (port 143) | XamSwapDisc sets the completion event the game waits on (every disc is the one game folder). | Exact; off at the user's word (FINAL FANTASY XIII waited for ever at "insert disc 2"). | None |
| `kernel_scatter_read_offset_zero` (port 143) | NtReadFileScatter at offset 0 reads at 0 (only -1 / -2 mean the file's position). | Exact; off at the user's word (from nx-mod/rexglue-sdk-nx). | None |
| `TW2DE_FNMADD_SIGN` (CMake, port 144) | fnmadd / fnmsub and their single forms with the PowerPC's sign of zero and NaN (tools/fnm_sign.py's REX_FNEG_FUSED, sdk/include/rex/ppc/fpu_fma.h). | Exact; off at the user's word (GCC folds -std::fma into FNMADD / FMSUB: +0 where the 360 gives -0, a NaN negated; Xenia's tests: 160 cases). | An instruction or two more a site (Katamari: 272 sites) |
| `TW2DE_VSHIFT_PER_BYTE` (CMake, port 144) | vsl / vsr with each byte's own shift count, as the hardware (rex/ppc/intrinsics.h). | Exact; off at the user's word (the ISA's uniform counts give the same either way; Xenia's tests: 453 of 475 vsl cases with mixed counts). | Five NEON instructions; the default vsl goes through memory |
| `vcmpbfp_cr6_exact` (codegen, port 144) | vcmpbfp.'s CR6 only "eq" (all within bounds). | Exact; off at the user's word (the mask form set "lt" when every element was out of bounds). | None |
| `vupkd3d_exact` (codegen, port 144) | vupkd3d128: NORMPACKED64 from the right doubleword with its biases; the most negative field a quiet NaN in NORMSHORT2 / NORMSHORT4 / NORMPACKED32's y and z. | Exact; off at the user's word (Xenia's x64 unpack, from nx-mod/rexglue-sdk-nx; NORMSHORT2's NEON form, tools/vupkd3d_neon.py, takes only the default form). | A compare a lane |
| `fpscr_moves_exact` (codegen, port 144) | mtfsf's field mask in the PowerPC's order, mffs's upper word 0xFFF80000, builders for mtfsfi / mtfsb0 / mtfsb1 / mcrfs. | Exact; off at the user's word (`mtfsf 1, f` did not set the rounding mode; Katamari uses only `mtfsf 255`, the same both ways). | None |
| `extra_instructions` (codegen, port 144) | Builders for ~43 instructions the generator traps on (sdk/src/codegen/builders/extra.cpp: vaddcuw ... vpkpx, lmw, ldbrx, stdbrx, rotld, mcrxr, mfvscr, mtvscr, the OE forms; isync, icbi, mtmsr, lvsl128 / lvsr128, the LRU-hint vector loads and stores). | Exact; off at the user's word: a game with none of them sees no change. | None |
| `vmx_360_estimates` (codegen, port 144) | vrefp, vrsqrtefp, vexptefp, vlogefp, fres and frsqrte from the hardware's tables, bit for bit (rex/ppc/vmx_est360.h: Xenia's console tables, xenia-canary pull request #1342; xenia-edge's for the square roots). | Exact to the console, but not the base's default (the exact division and square root, or port 72's NEON estimates); off at the user's word. | Slower than port 72's forms (a table look-up per lane) |
| `vmx_dot_360` (codegen, port 144) | vmsum3fp128 / vmsum4fp128 with the console's rounding (float64 sums truncated to single). | Exact to the console; off at the user's word. With it, `vmx_360_estimates` or `exact_fp` on, the hand-written natives (app/src/cpu/hot/hand.txt) still compute the default forms: the guard finds their copies (and the copies that call them) one unit off and turns them off (Katamari: 19 copies, 2026-11-16), so a game that turns these on brings its hand natives along. | Slower (a scalar double sum) |
| `exact_fp`, `exact_fp_functions` (codegen, port 144) | The FPU and vector float results the 360 gives where the host's differ (rex/ppc/fpu_exact.h: the first NaN operand in the 360's order, QNaN for an invalid operation, the single-precision instructions with a double denormal operand); everywhere, or in the listed functions. | Exact; off at the user's word (a game's code with valid inputs never sees a difference). | A test of each result |
| `exact_fp_log`, `fp_origin_log` (codegen, port 144; diagnostics) | Every instruction exact_fp would change reported once with its function (the line for exact_fp_functions); every float instruction that makes a NaN or an infinity of finite operands reported with the guest's callers (sdk/src/core/ppc_exact_log.cpp). | Diagnostics (Katamari's PC run, 2026-11-16: 35 instructions and 18 origins reported, among them an fdivs 1/0 at 0x82282D80 whose fmuls then gave x86's negative default NaN, FFF8..., where the 360 gives 7FF8...). | A test of each result |
| `banjo_renut_fetch_filters` (port 145) | A texture is sampled with the filters its shader's fetch instructions give (mag / min / mip, anisotropy) where they give one, not only the fetch constant's (render/fetch_filters.cpp, read from the microcode when a shader is made). | Exact; off at the user's word (FINAL FANTASY XIII's light shafts: a linear blur of a point-sampled mask came out stepped); the draws whose shaders give them take the full draw path. | Katamari's shaders give none |
| `crt_xmemcpy_as_memmove` (port 146) | The native XMemCpy (which a game maps its own block copy to) is a memmove. | Exact; off at the user's word (a game's forward block copy may be called with overlapping ranges, which memcpy leaves undefined; from nx-mod/rexglue-sdk-nx). | None |
| `xconfig_host_time_zone` (port 147) | XConfig's TIME_ZONE_BIAS is the console's time zone (its offset now, DST included), so a game's local time is the player's. | Off at the user's word (the base answered 0: every game showed UTC). | None |

## 6. fnxf_xiii's and rehatched-nx's fixes and accuracy options (ports 158-176 and 179), off by the same rule

The user's rule for ports from other games (section 5): fixes and accuracy options off, speed-ups on. A game that needs
one turns it on in its toml.

| Key | Port | What it does when on |
|---|---|---|
| `banjo_xtimer_clamp_past` | 159 | an absolute timer due time in the past fires at once (a due time of 0 overflowed) |
| `banjo_xam_profile_all_types` | 159 | XamUserWriteProfileSettings keeps the int, float, date and string settings too |
| `banjo_switch_close_shutdown` | 159 | closing from HOME runs the app's shutdown (at most 3 s) first |
| `banjo_mnk_pad_keystrokes` | 159 | PC: the keyboard as a pad for XInputGetKeystroke too |
| `banjo_deko3d_vertex_texture_barrier` | 161 | a draw whose vertex shader samples textures waits for the GPU's earlier writes |
| `banjo_deko3d_uam_pressure` | 163 | uam's register pressure passes (another DKSH cache file) |
| `banjo_deko3d_sample_mask` | 166 | the game's MSAA sample mask for each draw |
| `banjo_wait_absolute_timeouts` | 166 | a guest wait with an absolute timeout waits until that time (it timed out at once) |
| `banjo_renut_scaler_crop` | 169 | the scaler's source rect picks the part of the front buffer shown |
| `banjo_fence_waits_exports` | 170 | a D3D fence completes once pending memexport results are in guest memory (a GPU sync) |
| `banjo_vblank_from_display` | 172 | the guest's vblanks follow the display's refreshes, not a 60 Hz timer |
| `banjo_renut_all_surface_headers` | 174 | every bound surface's header kept as bound (with chain reuse and the scan-out hand-over off) |
| `banjo_renut_edram_carry` | 179 | a colour target first drawn in a frame without a clear starts from the picture last written over its EDRAM base (scaled; idle while blur_renut_edram_inherit is on) |

`banjo_deko3d_swap_interval` (port 165) is a setting, 1 as before.

## 7. Keys on in the base that a port turned off for its game (reported, not confirmed here)

Each is a port's own finding on its own game. None comes with a comparison against a reference that shows what breaks,
so the base's default stays; a port that sees the same turns the key off in its toml after its own A/B.

| Key (default here) | The port and what it says | Its evidence |
|---|---|---|
| `banjo_late_input` (on) | S4ep1-nx (2026-11-15): Sonic 4 reads its controller on a frame thread of its own, not on the thread that swaps; the delay held that thread back and the game ran at a quarter speed on Renut. The key assumes input is read on the thread that swaps: check where a new game reads it. Since port 2041 a reader with a clock of its own is left alone (`input_late_read_own_clock`, on): the key may stay on | 152-284 steps in 10 s against 845-889 (its slow-motion check). A behaviour fault, not a picture one: the default is the user's call |
| `banjo_deko3d_native_16bit` (on) | deadpool-nx (cc060d4a): off "to prevent black 16-bit texture corruption on Switch" (Deadpool, Unreal Engine 3) | None given |
| `blur_renut_texture_pool` (on) | deadpool-nx: off "to avoid stale render target reuse" | None given |
| `banjo_renut_dynamic_texture_rows`, `banjo_renut_stream_redeem` (on) | deadpool-nx: off "for UE3 streaming safety", "for UE3 vertex safety" | None given |
| `banjo_async_present` (on) | deadpool-nx: off "to prevent 60-130ms frame-pacing latency spikes" | The numbers only |
| `blur_small_alloc_mb` (32) | deadpool-nx: 0 (Unreal Engine 3's own allocator) | None given |
| `spin_hint_yield` (codegen, on) | deadpool-nx: off "for UE3 spinlock efficiency" | None given |
| `banjo_renut_keep_unused_targets` (on) | deadpool-nx (ea2dffc5): off | None given |
| `banjo_renut_const_nan_flush`, `banjo_renut_vertex_finite` (on) | banjo-nx (17984e41, 2026-11-20; the user's): off for N&B, "off what N&B does not need and 1.0.2 did not have" | renut-nx 1.0.2 drew N&B right without either |
| `banjo_renut_stream_redeem` (on) | banjo-nx (2026-11-20): off for N&B | 0-1 streams made cacheable again in 12 min of the game (render-thread-turn-offs.md's rule) |
| `dishonored_renut_vertex_readable_check` (on) | banjo-nx (2b6ff1dc, 2026-11-20): off for N&B (the user's) | None given |
| `sasrt_gpu_vs_input_mask` (on) | banjo-nx (2026-11-21, port 251's handoff): off for N&B | Two in-run A/Bs of 122 in Showdown Town (console c28, c34): on, render thread +0.6 % and +0.8 % a frame, fps -1.1 % and -0.8 %, GPU +0.3 % |
| `rr6_frames_ahead` (1) | ilomilo-nx (b2594c77, 2026-11-25): 0. Vertex explosions in the animated backdrop behind its menus and loading cards, on the console every time and in Ryujinx under load: with one frame ahead the game rewrites a dynamic vertex buffer for frame N+1 while the render thread still reads it for frame N (Renut reads a draw's vertices when the render thread reaches it). sasrt-nx's skinned models exploded the same way. The fix that keeps a frame ahead (copy such buffers when the draw is queued) is not written | The user on the console: "Frames ahead 0 fixes it performance is still good" |
| `blur_guest_cas_relaxed`, `blur_guest_fences_split`, `banjo_deko3d_compile_wait_boost` (on) | deadpool-nx (v1.0.1-1.0.2): off for Deadpool | None given |
| `kernel_scatter_read_offset_zero` (off) | deadpool-nx: on for Deadpool | None given |
| `banjo_deko3d_color_handover`, `banjo_deko3d_scanout_handover`, `banjo_deko3d_depth_handover`, `banjo_deko3d_draw_resolves` (on) | S4ep2-XBLA-nx (1753fa18, 0.5.1): all four off together for the special-stage pause and results screens' garbage (GitHub issue 1), on a renderer older than ports 198-318; its traces put the pause through the colour hand-over and the title through the drawn resolves (the title stayed wrong with them off). Port 466 keeps them on and hardens them: a target that loses a resolve has its later ones drawn, a new destination's first resolve is drawn, no read past the source | Its own console and frame captures, before the base's hand-over fixes (ports 279, 281) and port 466 |

deadpool-nx also turned on `blur_renut_edram_inherit` (off here, port 86), `audio_xma_output_done_when_drained` and
`audio_xma_kick_wake_idle_only` (off here) for Deadpool.

## 8. ilomilo-nx's fixes and options (ports 284-291), off by the same rule

| Key | Port | What it does when on |
|---|---|---|
| `ilomilo_renut_clip_disable` | 289 | a draw whose PA_CL_CLIP_CNTL has clip_disable gets depth clamping instead of clipping |
| `ilomilo_renut_rect_depth_clamp` | 289 | rectangle lists clamp depth instead of being clipped |
| `xam_guest_signin_on_connect` | 290 | a further controller signs in as a guest when it connects (Hexic 2 and ilomilo need it: their lobbies never open the sign-in screen) |
| `xam_guest_profiles` | 290 | players 2-4 are local profiles of their own, not guests (ilomilo's multiplayer takes no guest) |
| `ilomilo_physical_census` | 288 | a diagnostic: the live D3D physical allocations by size and caller, every 10 s |

On here: `ilomilo_renut_gs_no_clip` (port 284: the console's pixels cannot change) and `input_switch_player_numbers`
(port 290: the Switch's own numbering, checked with two players on the console).

## 9. asura-nx's and deadpool-nx's fixes and options (ports 292-318), off by the same rule

| Key | Port | What it does when on |
|---|---|---|
| `asura_vd_interrupt_fallback` | 295 | a 60 Hz host thread calls the guest's graphics interrupt callback |
| `asura_switch_keep_system_core_threads`, `asura_switch_ui_thread_off_core0`, `asura_guest_main_priority_30`, `asura_guest_workers_round_robin` | 296 | asura-nx's thread layout |
| `asura_renut_view_sync_32bpp` | 297 | every 32bpp EDRAM view pair converted, a pre-draw sync |
| `asura_renut_clear_aliases_32bpp`, `asura_renut_clear_binds_cleared_only` | 298 | clears through aliases; clears bind only what they clear |
| `asura_renut_stacked_resolve_alias` | 299 | a 2D-array texture over a resolve's slices copied from it (UE3's LUT) |
| `asura_renut_fixed16_bias` | 301 | the fixed16 bias clamp (with the package's `ASURA_GLSL_FIXED16_BIAS=1`) |
| `asura_renut_hw_srgb` | 302 | BC1-3 with gamma signs through sRGB views |
| `asura_renut_null_texel_opaque`, `asura_renut_set_texture_null_clears_fetch` | 303 | opaque black null textures; SetTexture(NULL) clears the fetch type |
| `asura_shadow_dirty_rect` | 304 | depth dirty rectangles (not exact) |
| `RENUT_VERTEX_INPUTS_POSITION5_7` (define), `ASURA_LOG_RSQ_ABS` (env) | 306 | POSITION5-7 inputs; LOG/RSQ of |x| |
| `asura_deko3d_vtx_state_dedupe`, `asura_deko3d_vtx_slot_bound` | 308 | plume's vertex state dedupe; slot 16 attributes left constant |
| `asura_renut_scale_without_composite_list` | 310 | the render height without a composite list |
| `deadpool_wildcard_star_dot_star` | 312 | `*.*` matches names without a dot |
| `deadpool_dlc_license_nonzero` | 313 | DLC with licence mask 0 reports 1 |
| `deadpool_frame_diag_at_s` (0), `system_core_duty_cap_pct` (0) | 314 | a frame diagnostic; the system core's duty cap |
| `deadpool_whole_sparse_streams`, `deadpool_edram_inherit_view_sync`, `deadpool_drop_unused_depth` | 317 | sparse whole-buffer streams; the inherit through a view; drop unused depth |
| `deadpool_switch_profiler_counters` | 318 | Renut's counters for the Switch profiler |
| `asura_renut_generic_keeps_clamps` (off since port 390) | 300 | the generic a draw takes while its variant builds keeps the 7e3 / fixed16 clamps; a clamped generic is not prebuilt, so the draw waits for its compile (a Gears of War port: render-thread stalls up to 492 ms). The cache tool makes those generics only with `DMC_VARIANT_GENERIC_CLAMPS=1` |

On here, each with a key to turn it off: 293's menu combo, 300's spec words, 307's fetch forms
(`ASURA_GLSL_FETCH_FORMS=0`), 312's file fixes (`*.*` apart), 313's content I/O, 315, 316's speed-ups, 317's capture reset,
318's FPS window. Left out on purpose: asura-nx's quiet report skip (and deadpool-nx's, the same): the 10 s report path
also runs banjo::hot::Report (the hot-count files), record::Report, ReportNvk and CodegenChecksReport, which logging off
would have stopped; its copy-tool change that ignores renut_config.toml's keep list (Katamari's copies would change);
deadpool-nx's TimerQueue rewrite, its streaming LZX helper (no caller without its own hook) and two tools.

## 10. S4ep2-XBLA-nx's fixes and options (ports 320-328), off by the same rule

| Key | Port | What it does when on |
|---|---|---|
| `s4ep2_deko3d_log_every_compile` | 320 | every deko3d shader compile's memory line |
| `s4ep2_view_sync_32float` | 321 | 7e3 and 32_FLOAT views of one EDRAM range carry their bits (with port 297's key) |
| `s4ep2_resolve_clamp_7e3` | 322 | 7e3 resolves with the exponent bias, clamped 0..31.875, no NaN |
| `S4EP2_GLSL_RCPZERO` (env, package time) | 323 | the waterfall pass: 1 / w gives 0 for w = 0 |
| `s4ep2_frame_capture`, `s4ep2_capture_auto_s`, `s4ep2_capture_combo` | 324 | frame captures |
| `s4ep2_prepare_shaders_list` | 325 | listed shader variants prepared before the game |
| `s4ep2_merge_shader_inputs` | 327 | vertex inputs missing from the declaration taken from the shader's vfetch |

On: `s4ep2_bad_call_registers` (320), CMake `S4EP2_HOT_SOURCES_WAIT_CODEGEN` (326). Not taken: S4ep2 turned off the four
deko3d resolve shortcuts together for its special-stage pause garbage (`banjo_deko3d_color_handover`,
`banjo_deko3d_scanout_handover`, `banjo_deko3d_depth_handover`, `banjo_deko3d_draw_resolves`: its 1753fa18) on a renderer older than
ports 198-318 (the hand-over fixes of ports 279 and 281 among them), never isolating which; section 7 lists it; port 466
keeps them on and hardens the colour hand-over and the drawn resolves instead. Its `sasrt_renut_depth_restore` on (the sun glow hidden
by the scene again) stays a toml setting: the base keeps it off (port 202: Sonic 4 Episode I's white sky with it on).

## 11. dmc_devil-nx's fixes and options (ports 334-357), off by the same rule

| Key | Port | What it does when on |
|---|---|---|
| `dmc_crt_cards_after_write` | 339 | the CRT memcpy / memset hooks mark the store cards after the write, behind a barrier |
| `dmc_renut_target_wide_alpha`, `DMC_TARGET_WIDE_ALPHA` (env, package time) | 344 | 16_16_16_16 targets with an exponent bias keep their wide alpha |
| `dmc_renut_handover_fullscreen_take` | 347 | an opaque full-viewport rectangle takes a handed target's image (corners unchecked) |
| `dmc_deko3d_uam_shared_barrier`, `_prmt_latency`, `_uniform_phi`, `_rescue_40` | 349 | uam compiler changes (each changes the shader cache's name) |
| `dmc_renut_hw_srgb_rgba8` | 350 | hardware sRGB views for RGBA8 / BGRA8 guest textures |
| `DMC_GLSL_PWL_FAST` (env, package time) | 355 | a four-line fit for the PWL gamma decode (up to 0.0019 off) |
| `dmc_renut_view_sync_write_seq` | 356 | halo3's view sync by the alias written last |

On: `dmc_static_modules` (334), `DMC_MODULE_CARDS` / CMake `DMC_MODULE_TARGET_FLAGS` (335), `dmc_update_patch_module_path`
(336), `dmc_dlc_katamari_packs_title_gate` (337), CMake `DMC_NACP_UTF8` (338), `dmc_record_index_pending_count` and
`dmc_end_vertices_flush` (340), `dmc_renut_stencil_keep_readonly` (345), `dmc_renut_color_handover_readonly` (346),
`dmc_gpu_depth_resolve_float_only_fb` (348), `dmc_deko3d_blend_words_needed` and `dmc_deko3d_srgb_register_kept` (351), the
tools' `DMC_VARIANT_GENERIC_TARGETS`, `DMC_GLSL_SAMPLERK_RAW`, `DMC_GLSL_OPT_PROCESSES`, `DMC_PACKAGE_PARALLEL` (352-354).
Not taken: its PC Vulkan SPIR-V fix-ups (800 lines naming no shader they fix), the libnx TLS slot sanitizing (it assumes
the layout before libnx 2.2.0: 27 slots at 0x108, where the base's libnx has 12 at 0x180), its own D3D device design
at DmC's addresses, the GLSL wave and texture-CSE passes (uam already folds them; mix(x, x, t) -> x is wrong for a NaN t),
the DLC extract-then-delete (it deletes the player's packages, against port 265), PC D3D12 samplers at 2048 (port 310
keeps 1024 until a runtime count). An idea only: its Wwise fix (dmc_wwise_fix.cpp, at TU1's addresses) closes a
race on Wwise's global callback that another Wwise game may share.

## 12. pokersmash-nx's fixes and options (ports 358-369), off by the same rule

| Key | Port | What it does when on |
|---|---|---|
| `kernel_main_thread_cpu0` | 359 | the title's main thread reads guest processor 0 (Poker Smash needs it) |
| `pokersmash_av_host_stack_scan` | 360 | the PC crash report's host stack words into the executable |
| `gamer_picture_user`, `gamer_picture_file` | 361 | a gamer picture from a Switch user's icon (0-7) or an image file |

On: `pokersmash_profile_save_no_throw`, `pokersmash_profile_settings_lock`, `pokersmash_profile_binary_limit` (358),
CMake `BANJO_HOT_SHARD_COUNT` 12 (363). Poker Smash's own toml sets `kernel_main_thread_cpu0 = true` and
`gamer_picture_user = 0` at its next sync. Not taken: its native D3D state-block capture and apply (its biggest console
win, 20.45 to 9.14 us a call, 49.1 to 62.1 fps), bound to its addresses and XDK 2.0.6534's device and block layout with
raw offsets; the two sampler-state natives (general, but nothing in the base calls them); its 16 hand-written natives,
GetFunction bindings and per-game defaults. Katamari does not use D3D state blocks (port 370's
tools/state_block_scan.py finds no capture or apply in it; in Poker Smash exactly its two), so the state block path
would gain it nothing: a port whose game shows candidates can copy pokersmash-nx 93873e35's hooks/state_block.cpp onto
port 341's offset table and run its check key. Idea only: the base's memcpy native fits XDK 2.0.6534's memcpy (-52 % on
its console).

## 13. ssasr-nx's switches (ports 372-385), off by the same rule

On since port 387 (the user, 2026-11-27): `ssasr_code_blocks_data` (the data and bss on 2 MB blocks; their size again
in heap, Beautiful Katamari 34 MB, so `= false` in the player's toml for a game short of heap; with no memory for the
copy, the code alone, and the status line says so) and `ssasr_capture_pool_mb` (64, since port 385). ssasr-nx's console
TLB test: the data on 2 MB blocks costs nothing (-0.2 ns a scattered access); the host heap +6.9 ns, as text and
read-only data had, but nothing moves it. ssasr-nx's console, Seaside Hill at 1,200 draws: the setter log and draw runs
together with the submit worker 31.3 ms a frame against 30.4 with the worker alone (+1.7 ms at 1,700 draws); each alone
against the worker alone (30.6, four races): the setter log 31.7 / 31.8 (+1.2 ms: logging every setter write costs the
game thread more than the rebuilt chunks save), draw runs 30.7 / 30.6 (neutral). Both stay off; the worker alone
-0.9 ms. ssasr-nx's host bundle (port 385's malloc growth, relaxed counters and SsFilter lookup, with its N18 tags
narrowing) against the build before it: 30.6 against 30.5 over four races each, exact but no console gain there.

| Key | Port | What it does when on |
|---|---|---|
| `ssasr_submit_worker` | 376 | the submit worker (the render thread +0.9 ms in ssasr-nx: check per game) |
| `ssasr_setter_log` | 376 | chunks only the setters wrote rebuilt on the worker (ssasr-nx's console: +1.2 ms a frame, the loser) |
| `ssasr_draw_runs` | 376 | staged draws in runs (Beautiful Katamari's PC renderer presented no frame with it; ssasr-nx's console: +0.1 ms, neutral) |
| `renut_occlusion_real` | 395 | occlusion queries answered with the GPU's real samples-passed count (needs `blur_renut_occlusion_queries` and a port's Issue and GetData hooks; Gears-NX: 23 -> 26-27 fps) |
| `ssasr_handover_pingpong`, `ssasr_diag_pingpong_cover` | 394 | a resolve left in the target and handed over at a proven full cover (its proof knows ssasr-nx's full-screen vertex shader only) |
| `ssasr_renut_host50_off` items 360, 361 (N60, N61) | 394 | the next capture's buffer prefetched for writing; SsFilter's memo (ssasr-nx's console: 0.7 ms a frame slower) |
| `ssasr_tags_narrow`, `ssasr_tags_narrow_map` | 388 | the state tags the map names stand for its chunks alone (the map is the game's: none in the base; ssasr-nx's console: no gain) |
| `ssasr_renut_depth_slices` | 378 | depth resolves into stacked slices beyond 0 (a picture change) |
| `ssasr_diag_watch_cs`, `ssasr_diag_watch_hooks`, `switch_profile_addresses` | 372, 381 | diagnostics |
| `SSASR_CALL_RELOADS=1` (env, post_codegen) | 379 | reloads after calls forwarded by the call write summaries |
| CMake `SSASR_RELAXED_FLOATS` | 380 | floats in single, contracted and reciprocal (the picture can change: the user's call per port) |
| CMake `SSASR_NON_EXACT` | 380 | NaN-sign freedom, loose stack forwarding, loose loop barriers |
| CMake `SSASR_STALE_CENSUS`, `SSASR_MEMO_CENSUS`, `SSASR_GUARD_RELAXED_FLAGS`, `SSASR_NO_AB` | 380 | census and test builds |
| CMake `SSASR_NO_THREADSAFE_STATICS_MORE` | 383 | ten more renderer files without thread-safe statics |
| `RENUT_INTERPOLATOR_POSITION1` (define) | 382 | POSITION1 as an interpolator (re-keys every shader) |

Before a port turns a non-exact switch on, its census on the port's own race (ssasr-nx's list): ABI trust and r1
assume, the guard race and the r1 mirror (0 differences); the frame elisions, SSASR_STALE_CENSUS (every reader a dead
restore or the guard's own compare); loose barriers, tools/find_self_loops.py on the Switch ELF against a build with
every barrier kept (a new branch to itself is a poll turned into a spin: a console hang; each port lists its own in
app/config/loose_barriers_keep.txt, ssasr-nx had ten; the barrier is a compiler barrier only, so CPU ordering is unchanged); relaxed floats,
SSASR_GUARD_RELAXED_FLAGS and the "[census] ssasr non-exact" count (ssasr-nx: 72 differences, all a zero's sign);
NaN signs and loose forwarding, the guard on ARM too; the near-exact cases, the PC race's counters; denormal flush
(REX_SSASR_PURE_FLUSH) only where its census is 0 (ssasr-nx: 467,812 a race); LiveOut trimming, the poison race.
Not taken (ssasr-nx's game layer): its hook addresses and device layout (XDK 2.0.9328), its hand natives and their
keys, its CRI USM movie hook, its resampler NaN guard and job-pool lock (at its addresses), its tomls, scripts and
packaging. An idea for other ports: a rare crash calling guest 0x3 around a thread burst can be a free list popped
without its lock.

On, and checked on Beautiful Katamari (2026-11-27): a fresh code generation with the new passes (2,653 copy members
taking their registers by reference, 3,985 calls without a hand-over), the PC guard race (159.6 M copy calls compared;
the generated-code self-checks, the r1 mirror and 4.7 M stack forwards 0 differences). Three copies differed in a
NaN's sign only (sub_8221AC68, sub_8221AE70, and sub_8221BC58, which inlines both; inputs 0x7FC00000 / 0xFFC00000
through vmaddfp / vnmsubfp): the two copies' own text has nothing from this sync (no reference member, forward, vector
copy or float rewrite), so the NaN-sign class already known, not a change of these ports; the guard turned them off.
`ssasr_capture_pool_mb` 64 (port 385) is a default, not an off switch: 32 gives the old cap.

## 14. pgr3-nx's, wwe2k14-nx's, fnxf_xiii-2's, vivapinata-nx's, watchdogs-nx's, fnv-nx's, pgr4-nx's, ds2-nx's, upstream ReXGlue's, Theft4-NX's, BigTheftNX-4's, kanelynch-nx's and f3-nx's switches (ports 538-623), off by the same rule

| Key | What it does | Why it is off |
|---|---|---|
| GLSL passes `negabs` and `selconst` (port 538, tools/deko3d_glsl_opt.py; out of DEFAULT) | negabs folds the Xenos `-abs(x) > 0` (always false); selconst redirects selects on constants. | negabs is not exact where uam folds `0 * c` (PGR3 kept a per-shader exclusion list: tools/glsl_pass_exclude.txt); selconst is exact but made PGR3's pixel code 0.63 % longer. A port checks its variants with tools/shader_equiv.py before adding either through its own pass list. |
| `input_right_stick_throttle` (port 540) | The right stick pushed right as RT (ZR still the whole trigger), the game given a centred right stick. | A control choice for a racing game with a digital ZR, not a fix. |
| `banjo_deko3d_float_depth_unorm24` (port 543) | Float depth (format 23) drawn as 24-bit unorm with stencil on deko3d: half the depth bytes. | Not exact: depth in 2^-24 steps, less precision near the near plane for a non-reversed depth. WWE 2K14: +4.5 fps in a fill-bound scene. A port checks its picture first. |
| `input_rumble_shaped` (port 543) | The 360's two motors through a shaper (gate, kick, fade, release) into HD rumble bands. | A matter of feel (WWE's buzzed without it because the game holds a motor on). |
| `physical_alloc_widen_fallback` (port 543) | A full ranged physical allocation tried below its window, then anywhere. | Not exact: memory outside the window the game asked for. A crash guard for a game that fails there. |
| `renut_fetch_by_base` (port 544; its census `renut_fetch_by_base_census` is on) | Fetch constants of type 0 with no texture sampled from the header last bound or resolved at their base page. | Closer to the 360, but a page reused for other data could give a stale header; the census line says whether a game meets such constants. |
| `renut_read_waits_exports` (port 549, from fnxf_xiii-2) | A file read into guest memory first drains the render queue and waits for the memexports pending over its buffer, while export draws were recorded in the last 2 s. Closer to the console. | Each such read waits for the render thread; a port that sees GPU-written data come back over a file it read (FF XIII-2's save cards) turns it on. |
| `input_single_player` (port 552, from vivapinata-nx) | Every controller is player 1 (guest user 0, the profile); their buttons and sticks merged. | A multiplayer game would lose players 2-4 (users 1-3 report no controller); a single-player port whose handheld takes player 1 from a Pro Controller turns it on. |
| `banjo_deko3d_uam_max_glsl_kb` (port 558, from watchdogs-nx; 0) | A run-time shader compile of more GLSL than this many KiB is refused instead of run (uam ran Watch Dogs out of memory on a 600 KiB shader). | A refused shader draws nothing: a port that would rather lose those draws than its process sets it, with the shaders precompiled into its DKSH cache. |
| `banjo_deko3d_uam_dual_issue_pass` = false (port 567, from fnv-nx; true) | uam skips its dual-issue pairing pass on Maxwell: the emitter never dual-issues here, and the pass's search stalled on Fallout: New Vegas's largest pixel shaders. | Not exact in order: the pass also moves an independent instruction between two others, which may have hidden latency; 176 of Katamari's 195 shaders change order. A port with compile stalls tries it on the console. |
| `RENUT_VERTEX_INPUTS_POSITION5_6` (define, shader_common.h; port 576, from pgr4-nx; 0) | Vertex inputs POSITION5 and POSITION6 at locations 30-31 (with NORMAL2 on). | A game's own need (PGR4's 24 shaders); cannot be on with asura-nx's POSITION5-7. |
| `RENUT_INTERPOLATOR_TANGENT1` (define, XenosRecomp/renut_interpolators.h; port 576, from pgr4-nx; 0) | A TANGENT1 interpolator, last, in XenosRecomp and the host geometry shaders alike. | Changes every game's shader interface (every package and DKSH cache made again); PGR4's shaders need it. |
| `ssasr_renut_host50_always_compare` (port 594, from Theft4-NX; empty) | Device chunk offsets the marked deltas (ssasr_renut_host50 #2) compare at every delta: the chunks a game changes with no mark. | Each game's own (GTA IV: "0x3100,0x3140,0x3180"): the warning "device chunk +N (0xN) changed with no mark" names them (porting prompt step 7 m). |
| `ssasr_renut_host50_learn_chunks` (port 594, from BigTheftNX-4; 0) | A chunk the sparse check finds changed with no mark is compared at every delta from then on, up to N, instead of the marked compare going off for the run. | Each new such chunk can be a delta behind for up to ssasr_renut_host50_mark_check deltas before it is found. A port lists its chunks in ssasr_renut_host50_always_compare first. |
| `renut_dynamic_cpu_side` (port 593, from Theft4-NX; -1, as before) | 1: dynamic resolution's CPU side is the render thread's busy time alone, not the larger of it and the game thread's frame; 0: the GPU budget alone. | The game thread's frame is the right side for most games; a game whose own thread waits on its workers never steps down with it (GTA IV): that game takes 1. |
| `ssasr_oob_triangles` (port 394 from ssasr-nx, off since port 600; false) | An indexed triangle list whose indices run past its vertex buffer's fetch range drawn up to its first triangle that does, as the 360's zero fetches leave it (ssasr-nx's particle batch: big coloured triangles without it). | Two guest-memory reads an indexed draw, ~3.3 % of GTA IV's render thread on Theft4-NX's console with no cut; Katamari never cuts one. ssasr-nx sets it true in its toml (it relied on the old default). |
| `guest_readonly_as_readwrite` (port 604, from kanelynch-nx; false) | MmSetAddressProtect's read-only requests leave the pages writable (MmQueryAddressProtect still answers read-only): on the Switch a read-only guest page is unmapped, so every read of it goes through the fault handler (Kane & Lynch: ~95,000 a second; on, 0). | A game that writes to memory it made read-only would have crashed on the 360 and does not here. A port whose `[readonly]` warnings and switch_read_fault_census show such reads turns it on. |
| `RENUT_VERTEX_INPUTS_COLORS`, `RENUT_INTERPOLATOR_COLOR2_4` (defines, XenosRecomp and the host shaders; port 609, from kanelynch-nx; 0) | Vertex inputs COLOR2-7 and BINORMAL1 at locations 23-27 and 29-31; COLOR2-4 interpolators after TANGENT1 (the geometry shaders pass them on). | Each changes every shader's interface (every package and DKSH cache made again); the first shares its locations with MORPH, POSITION5_7, NORMAL2 and POSITION5_6 (a compile error). A port whose DXC errors name those inputs turns them on. |
| `f3_resolve_lock_readback` (port 618, from f3-nx; false) | A CPU lock of a 32-bit 2D texture a resolve has written reads the resolved image back into guest memory first (Fallout 3's save thumbnails: noise without it). | F3NX saw objects float after autosaves with an early form, and each such lock waits for the GPU. A port whose saved pictures (thumbnails, photos) show noise turns it on and checks the picture and the game around the save. |
| `fnv_deko3d_split_draws` (port 619, from FNV-NX by way of f3-nx; 0) | A deko3d command list of that many draws (at least 64) split as a long frame is, so the GPU starts on a heavy frame's first part. | Each split costs a submission and the next slot's wait (F3NX keeps 0); with banjo_deko3d_kick_submit on, a limit over 200 is never reached. For a port whose console profile shows the render thread and the GPU taking turns, by an A/B. |
| `input_achievements_zl_zr_right` (port 621, from f3-nx; false), `input_lr_zl_ab_lap` (false since port 715) | ZL+ZR+Right opens the achievements list; the second, L+R+ZL's GPU A/B lap (a development tool). | Player-build choices: a game may use those buttons. A port that turns input_lr_dpad_menus off for its players sets these with it. |
| `RENUT_GLSL_TEMPS_DECL_ONLY` (env, tools/deko3d_glsl.py; port 596; unset) | The kill switch of port 596: every `uint _N = expr;` temporary resolved by its declaration, as before. | Off is the fix; on only to compare a package with the old converter's. |
| `RENUT_TRANSCENDENTAL_BITS` (env, XenosRecomp; port 590, from upstream ReXGlue SDK v0.13.0; unset) | The results of EXP, LOG, LOGC, RCP*, RSQ* and SQRT rounded to N mantissa bits (upstream: 21), as the Xenos is thought to give them. | The Xenos' precision is not known; on, most shaders change (Katamari: 90 of 195), so a port's package and DKSH cache are made again. A port whose picture differs around such results makes its package with it and compares. |

## 15. blacklight_reswitch's (prototype-nx's) switches (ports 670-689), off by the same rule

| Key | What it does | Why it is off |
|---|---|---|
| `prototype_submit_spin_us` (port 675; 0) | The submit worker looks at its empty ring that many microseconds (0-2000) before it sleeps, so the drawing thread's next push wakes nobody. | One game's console measurement (~2,100 wake-ups a second there), and it holds a core busy while it looks: a port A/Bs it on its own scene. |
| `banjo_display_sync_no_late_snap_multi` (port 677; false) | The display sync's no-late-snap rule also at caps of two refreshes or more (30 fps at 60 Hz): a frame below the cap is never held to the grid. | Not exact: a frame released off the refresh grid can be shown for an uneven number of refreshes. One game's console run only. |
| `renut_early_physical_mb` (port 679; 0) | Reserves that many MiB of guest physical memory (and the record heap) before the game starts, for the renderer's own blocks. | Only for a game whose own memory setup takes all the free physical memory (a port used 10); for any other it takes memory the game would use. |
| `renut_boot_marks` (port 682; false) | Writes the start's stages and the first 40 file opens as lines of boot.txt beside the NRO (read from the toml after it is loaded). | A diagnostic that writes to the card: for a black screen that dies before the log. |
| `prototype_kernel_wait_census` (port 678; false) | Every 10 s a log line of the guest's blocking waits (thread, caller, object, time) and who signalled those objects. | A diagnostic: a lock and a table update on every wait and signal. |
| `RENUT_RECOMP_PRECISE_POS` (env, XenosRecomp; port 684; unset) | The vertex shader's position written `precise`, so a Z pre-pass and the colour pass give the same depth bits for a depth-EQUAL test. | It changes every vertex shader's text (a new package and DKSH cache) and can cost speed; a game whose objects fail a depth-equal pass turns it on and compares. |
| `RENUT_DEKO3D_RECT_CLIP_ONE` (compile-time define of the host geometry shader; port 689; undefined) | On deko3d, the clipping rectangle-list geometry shader writes a clip distance of +1 (nothing clipped). | Not seen to fail in this base; prototype-nx's uam failed to compile a shader reading all three clip distances. A port whose rectangle_list_gs does not compile turns it on; a rectangle list under a user clip plane is then drawn unclipped. |
| `REX_SETJMP_CTX_ON` (compile time, pch.h; port 671; undefined) | A guest context copy kept with each host jmp_buf and put back when `ppc_setjmp` returns from a longjmp. | Redundant here: the generated setjmp already copies ctx into `env` and writes it back (builders/context.cpp). Costs about 3 KB a setjmp and a never-freed context per jmp_buf address. For a path that reaches `ppc_setjmp` without the generator's copy. |
| `replaced` (option of localized.txt lines; port 686) | A listed function an app hook replaces may be named by app sources; its hook starts off and it is not counted as a native. | A list option, used by no list here. |
| `RENUT_PACK2101010_OFF` (env, post_codegen; port 687; unset = the pack is on), `REX_VSLO_MEMCPY` (compile time; port 672; undefined = new form on), `codegen_dcbz_whole_line` (port 670; true) | Kill switches of exact changes that are on: the NEON 2:10:10:10 pack, the table lookup for vslo / vsro, the 128-byte dcbz (xenia-canary's rule; xenia master has 32 bytes). | Listed so that a miscompile can be bisected: they are on because they are exact or closer to the 360. |

## 16. Street12-NX's switches (ports 690-703), off by the same rule

- `REXGLUE_SWITCH_LINK_MODULES` (port 691, CMake): off since the merge. ON links a game's other guest modules into
  the NRO; a game that already links its own modules (dmc_devil-nx) would link them twice, so each game with a second
  module turns it on in its own CMake call (Street12-NX does).

| Key | What it does | Why it is off |
|---|---|---|
| `input_switch_pairing_plan` (port 694, from Street12-NX; false) | Controller pairing by console mode: docked or on a table the handheld pad is not a player and No1-No4 are players 1-4, handheld mode the handheld is player 1 and No1-No3 are 2-4; the controller applet asked for one player alone (single mode) or the wireless slots left; a neutral gate after the applet; the applet opens by itself when the last controller is gone. `rex_input_show_controller_applet()` for an app. | A behaviour change for every game (who is player 1, a system applet opening by itself). For a game with local multiplayer that wants it (FIFA Street: its toml); check the players in handheld, tabletop and docked mode. |
| `input_switch_latch_presses` (port 695, from Street12-NX; false) | A button pressed and let go between two of the game's reads is held for the rest of the frame; a right-stick flick let go between them is reported at its furthest. | Not what the console's XInput gives (the state at each read); it changes the input of any game. For a 30 fps game whose quick taps are lost (FIFA Street's fake shots, skill moves). |
| `street12_fetch_suffix_align` (port 696, from Street12-NX; 16, the base's) | 4: a vertex fetch range read inside a queued copy at a word's phase, not 16 bytes'. | Exact for the bytes, but the aw4 shader pass (tools/deko3d_glsl_opt.py) loads 16 bytes at every slot base: only for a shader package with no aw4 shader (FIFA Street's: 0 of 19). |
| `street12_present_two_refreshes` (port 697, from Street12-NX; false) | At a numeric frame_cap of two refreshes or more, each image is presented half a refresh before its frame's last refresh (even 33.3 ms steps at 30 fps). | Holds the render thread up to a frame; a pacing choice for a game fixed at its cap, measured on one console game. |
| `renut_limiter_spin_hint` (port 698, from Street12-NX; false) | The frame limiter sleeps to 50 us before a release and spins on the CPU's yield hint, in place of 400 us of kernel yields. | A sleep's overshoot on Horizon can exceed 50 us, so a release can come later than the base's; a console A/B per game. |
| `street12_target_preload_mb` (port 699, from Street12-NX; 0) | Render target blocks of the largest set alive at once (deko3d_targets.txt) made ahead at the start, up to this many MB, into the target block cache. | Holds that memory from the start and writes a file on the SD card; needs `sasrt_target_block_cache_mb`. For a game with the match-start stutter and the room (FIFA Street: 128). |
| `renut_handover_retry_failed` (port 703, from Street12-NX; false) | A failed draw-out of a resolve left in its target's image stays pending for the next use. | A destination that can never be drawn would keep its target counted as holding it and be tried at every use; the base's port 466 quarantine answers a lost resolve. For a port that shows a stale destination after a failed draw-out. |
| `REXGLUE_FUNCTION_TABLE_MOVE` (env of the generator run, port 690; unset = on), `REXGLUE_SWITCH_LINK_MODULES` (CMake, port 691; OFF since the merge, see above), `STREET12_MODULE_PASSES` (env of post_codegen, port 692; 1) | Switches of the multi-module work: 0 / OFF keeps the old behaviour (every table at its image end, modules SHARED, store cards only for other modules). | 690 and 692 on (exact; a game with one module is unaffected), 691 off (see above); listed here as the kill switches. |

## 17. pgr4-nx's fourth render-thread round (ports 704-708): the pin for now, and the measured-slower keys, off

- `RENUT_PIN_HOT_CODE` (port 704, CMake, Switch only): OFF for now, at the user's word (2026-12-10: "don't bother with the pin for now"). pgr4-nx measured -8 % to -11 % on its render thread with it; tools/switch/renut_switch.ld holds pgr4-nx's plan with PGR4's sizes, so a game re-sizes it from its own ELF before turning it on (`python tools/switch/pin_plan.py --elf X.elf --target-elf X.elf --layout 12 --phases 0x400,0x3640,0x3540,0x18c0,0x1fc0,0x1d40,0x3a00,0x440,0x1040,0x2180,0x34c0,0x1a00 --write`). NFSMW-Renut with its own plan and profile (2026-12-11): render thread 22.7 -> 21.9 ms a frame in its heavy windows. The plan holds for one build: after a new PGO profile, or any change of the pinned functions, the link stops with "cannot move location counter backwards"; link once with libnx's own switch.ld, run pin_plan.py on that ELF, link again.

| Key | What it does | Why it is off |
|---|---|---|
| `renut_memo_set_second_lines` (port 661, A/B 569; on until port 708) | The texture memo set's prefetch asks for each way's second line too. | PGR4's line bench +0.11 %, balanced +0.20 %: the extra prefetches cost more than the wait they save. |
| `renut_mesh_prefetch_hit_lines` (port 708, A/B 575) | A mesh object's prefetch asks for the lines a hit reads, not the guest ranges' line. | +0.57 %, balanced +0.13 %. |
| `renut_kept_headers_prefetch` (port 708, A/B 580) | With renut_fast_prefetches_late, the kept texture slots' guest headers are still asked for at the fast path's start. | +1.68 %, balanced +0.53 %. |
| `renut_ring_run_delta_lines` (port 708, A/B 584) | A ring run's next delta prefetched whole. | -0.10 %, +0.01 %: nothing. |

## 18. Game-code batch 1's measured-slower parts (port 709)

| Switch | What it does | Why it is off |
|---|---|---|
| `RENUT_LOCALIZE_HOT_MEMBER_FACTOR` (idea 98; 1 = off, 4 = on) | A callee at least a quarter as busy as its root may bring a call tree of up to four times the member cap into the root's closure. | With 142 and 127 it made the copies of Beautiful Katamari's draw / job thread 11 times bigger (sub_82746B70: 14 KB to 157 KB) and that thread 12-13 % slower a frame on the console; off, it came back 12-15 %. |
| `RENUT_LOCALIZE_HOT_CLOSURE_FACTOR` (idea 142; 1 = off, 2 = on) | Such a callee may take a full closure past its budget, up to twice it. | As above. |
| `RENUT_LOCALIZE_HOT_INLINE` (idea 127; 0 = off, 1 = on) | A member a counted run entered a million times is inlined at up to four call sites. | As above (nested, the copies multiplied). |
| CMake `RENUT_CARD_MARK_OUTLINE` (idea 70, OFF; was `RENUT_CARD_MARK_COLD`, ON) | The copies' card mark called out of line and cold. | The call ran at nearly every flush (1.2 % of the main thread in it alone); inline, the threads that run game code took 2-3 % less a frame. |

## 19. pgr4-nx's hand-off 5 (ports 710-714): the keys off

| Key | What it does | Why it is off |
|---|---|---|
| `renut_marks_learn` (port 710, A/B 593; on in pgr4-nx) | A chunk the marks' sparse check finds changed with no mark is compared at every delta from then on, so the marked compare stays on. | As port 594's own learning (`ssasr_renut_host50_learn_chunks` 0): a newly learned chunk can be a few deltas behind until the check finds it. A game's known unmarked chunks go in `ssasr_renut_host50_always_compare` (exact from the start; PGR4: "0x2F80"). |
| `renut_next_delta_prefetch` (port 710, A/B 601) | The next draw's delta buffer fetched for writing at a draw's end. | No gain (+0.001 ms). |
| `renut_groups_uncompared` (port 711, A/B 597) | Constant groups taken uncompared. | The render thread +1.1 %. |
| `renut_capture_reuse_older` (port 712, A/B 604 / 605; 0) | The pool's captures taken 512 (128) before the free list's end. | +0.33 / +0.18 ms: the newest captures are still in the shared L2. Do not try. |
| `renut_setter_device_cached` (port 712, A/B 612) | DeviceAt from the setter line. | No gain. |

## 20. The SDK's developer windows on L+R and the D-pad (port 715)

| Key | What it does | Why it is off |
|---|---|---|
| `input_lr_dpad_menus` (port 560; false since port 715) | L+R with a D-pad direction opens the SDK's developer windows: the debug overlay, the settings, the log, the achievements. | The user, 2026-12-11: "make sure your extra dev menus with L+R and D-pad are turned off by default with only the L+R+A+B+X+Y menu accessible by default". A developer's toml turns it on. |
| `developer_windows` (port 1970; false) | On a PC F2 to F5 and Backtick open the developer's windows: the debug overlay, the SDK's settings, the profiler, Renut's log, the console. | The user, 2026-12-28: "make sure the debug menus are off by default". A developer's toml turns it on. |
| `input_lr_zl_ab_lap` (port 621; false since port 715) | L+R+ZL starts the GPU A/B test lap. | The same: a development tool. |

## 21. pgr4-nx's hand-off 6 (ports 728-731): the keys off

| Key | Why off |
|---|---|
| `renut_lsfg_mode` (0) | Frame generation is the player's choice (the menu's row) and needs their own shader cache; not exact (generated frames) |
| `renut_fxaa_fused`, `renut_smaa_fused` | The AA folded into the upscale: slower on the console (pgr4-nx) |
| `renut_fxaa_copy` 4, `renut_fsr_masked` | The masked forms: slower (FXAA 2.40 ms, FSR 5.07) |
| `renut_diag_bench_cycle` ("") | A console A/B tool |

## 22. ds2-nx 0.0.6 / 0.0.7 (port 735)

| Key | Why off |
|---|---|
| `xam_region_from_language` | A console's region is its hardware's; a game may change more than its text by region (50 Hz modes). Dark Souls II turns it on |

## 23. LLVM BOLT (port 737)

| Key | Why off |
|---|---|
| `RENUT_SWITCH_BOLT` (CMake) | A separate experiment: the NRO grows by its two reserves (176 MB) and only a BOLT pass uses the layout (docs/bolt-switch.md) |

## 24. Three ports of 2026-12-12 (ports 739-752)

| Key | Why off |
|---|---|
| `banjo_renut_heap_walk_every` (0) | 25-46 ms on the render thread with the malloc lock held, for a log line (port 744). 10 gives the heap's in-use figures every 5 minutes while a port's memory is looked at |
| `RENUT_SUBMIT_RUN_DRAWS` (CMake, 6) | 14 gained 0.4-0.9 fps in one game, 30 lost 1.8 (port 745): a port whose drawing thread limits the frame measures it |
| `RENUT_HOOK_BISECT` (CMake) | A porting diagnostic (port 746) |
| `input_switch_handheld_last` | For scripted console runs only (port 748) |
| `renut_early_depth_shaders` (empty) | Only a port knows which of its shaders cannot discard (port 751). Worth a look when the GPU limits the frame and a world shader with a clip of its own is the heaviest |
| `renut_ms_resolve_draw` | No gain on the console: in Katamari at 4x the drawn colour resolves cost 0.875 ms a frame against the 2D engine's 0.375 (2026-12-12, A/B 613), and 11 of 27 checks had up to 610 of 921,600 texels off by 1 of 255 (port 752). It is off by default in Fallout 3's port, its source, too. A game with many resolves a frame may measure it again |

## 25. NFSMW-Renut's fourth core (port 758)

Off at the user's word (2026-12-14). The two lines go together; without them the Switch build does what it did before port 758.

| Key | What it does |
| --- | --- |
| `switch_thread_cores` = `"NAME=0xF@3"` (empty) | A heavy game thread may use every core and prefers the fourth, so it does not wait there behind the system and the audio. NFSMW 25.0 -> 27.7 fps by its author's numbers; here it has only been shown to run, its final form not yet on a console. For a game that a second heavy thread limits |
| `switch_overlay_own_thread` (false) | Status Monitor's frame rate from a thread of its own, and the heavy thread off the fourth core for `switch_overlay_core_gap_ms` (20) every 500 ms, so that the number keeps moving |

## 26. pgr3-nx's GPU round (port 794): what stays off in the base

| Key | What it does |
| --- | --- |
| `pgr3_post_handover` (false; on in pgr3-nx, A/B 433) | A resolve left in a colour target's image is not copied out when a full-screen pass is proven to draw over the whole target (pgr3-nx: GPU 29.77 -> 28.57 ms). The proof knows PGR3's post-processing vertex shader (32A7425940BCD513) alone; on, every other game's draws into a handed target take the slow path for nothing. A port that adds its own full-screen vertex shader to `Pgr3Cover` (render/draw.cpp) may turn it on |
| `pgr3_gpu_view_cull` (false, A/B 451) | Draws wholly outside the view left out: exact (372,827 draws checked on the GPU, 0 with a triangle), GPU -0.37 ms, render thread +1.63 ms in PGR3. Off where the render thread is the limit; it needs a box per mesh from the game's own constants |
| `pgr3_cube_half_rate` (false, A/B 446) | A 256x256 reflection cube drawn half its faces an update: NOT exact (the other faces keep the last update's image); about half of PGR3's cube's 3.8 ms |
| `pgr3_gpu_diag_nofill`, `pgr3_diag_ablate`, `pgr3_diag_dump_commands_s`, `pgr3_diag_view_cull`, `pgr3_diag_vertex_layouts`, `pgr3_diag_post_cover`, `pgr3_diag_post_poison` (all off; A/B 432, 434-449, 452) | Measurements: 1x1 scissors, one triangle a draw, commands left out or made twice, the frame's depth kept, the draw census (logs/draws.csv beside the NRO), the cover proof's answers. NOT pixel-identical when on |
| `renut_deko3d_uam_dfdy_exact` = false (on by default) | uam patch 17 undone: Mesa's dFdy, always 0 on deko3d. Its own DKSH cache file (deko3d_shaders_f1471_x1.bin), and SMAA's three-sample edges fall back to four |
| `negabs` in tools/deko3d_glsl_opt.py's default (out) | pgr3-nx runs it after checking its own shaders (its tools/glsl_pass_exclude.txt lists the eight it would change); 0 * c is not 0 for a negative, infinite or NaN constant c |

## 27. The base's measurement switches (ports 798-800)

For timing runs only; a normal build is as before with every one of them at its default.

| Key | What it does |
| --- | --- |
| `RENUT_PREFETCH_AB` (CMake, off) | The prefetch rule groups of app/src/cpu/hot/prefetch_ab.txt follow the in-run A/B (targets 630-639; 623-629 for single new rules against the ones they replaced, port 1520), so one console run times each group on and off (port 798) |
| `RENUT_PREFETCH_FAR` = OFF (CMake, on by default) | The prefetch rules' far offsets left out, to time them (port 798) |
| `RENUT_HOT_OPT` (CMake, empty) | Extra compiler options for the hot units alone (port 800). Measured on the console: every hot unit at -O2 made the main thread 3.3 % slower; keep -O3 and use a game's own banjo_hot_opt.inc for its worker roots |
| `RENUT_HOT_NATIVES_O3` (CMake, off) | With `RENUT_HOT_OPT`, the hand-written natives kept at -O3 (port 800). Measured with `RENUT_HOT_OPT=-O2`: main +0.4 %, job threads -1.9 % against the plain -O3 build |
| `RENUT_HOT_OPT_NAMED=1` (environment at post-codegen) | The post pass reads banjo_hot_opt.inc as hooks again, as before port 800's fix: a regeneration then leaves Beautiful Katamari's 243 localized copies out. For a check only |
| tools/miss_replay.cpp's model flags | The memory predictor's constants (port 799); the defaults are the old model |

## 28. The peer ports of 2026-12-17 (ports 802-901): the keys off

From tekken6-nx, MUA-nx 0.8.0 and pes13-nx. Each fixes something in its own game and is off here by the rule above; a game
that needs one turns it on in its own toml. ncaa14-nx's ports (890-901) are all on: they do what the 360 and its kernel
do, or are build tooling.

| Key | What it does |
| --- | --- |
| `jump_table_reject_earlier_target` (codegen toml, false) | A detected jump table whose entries reach an address before the function's start after a run of targets inside it is rejected as a whole (the bctr dispatches through CTR), not cut short to the default trap. Changes what a port's code generation makes; Tekken 6 sets it (port 802, tekken6-nx) |
| `thread_pulse_latch_names` (empty) | A PulseEvent on a named guest event that finds nobody waiting is kept for the next blocking wait. Needs `thread_event_pulse_exact` (port 404); Tekken 6 names RainCondvar, whose rain jobs froze at 0 fps without it (port 803, tekken6-nx) |
| `input_handheld_player_one` (false) | In handheld mode the console's own Joy-Cons are player 1 and wireless controllers players 2-4. It changes the player numbering (port 806, tekken6-nx) |
| `xam_all_users_signed_in` (false) | Users 1-3 answer as user 0's profile, so a game that watches the sign-in of whoever pressed START does not loop on "the gamer profile has changed" (Tekken 6 sets it; port 808, tekken6-nx) |
| `xam_gamer_picture_transparent` (false) | A gamer tile with no picture is transparent black instead of opaque white. It changes a game's picture (port 809, tekken6-nx) |
| `mua_xma_stop_at_buffer_change` (false) | An XMA decode pass stops where the read enters the other input buffer. A game that fills both buffers and kicks once would wait for its next kick; MUA's toml turns it on, though its PC runs showed no change in the sped-up music (port 811, mua-nx) |
| `kevent_guest_reset` (false) | A manual-reset event follows a reset the game writes into its own KEVENT header (an inlined KeResetEvent); it writes guest memory for every manual-reset event. MUA's toml turns it on (port 812, mua-nx) |
| `RENUT_VERTEX_INPUT_PSIZE` (define, 0) | PointSize 0-2 as vertex inputs at locations 29-31, for a vertex shader that reads PSIZE as an input (MUA's particles). A compile error with another set that takes 29-31; takes effect at a port's next shader-cache rebuild (port 820, mua-nx) |
| `renut_cube_twin` (false) | A 2D texture a shader samples as a cube gets a cube made of it (its image on all six faces) instead of the null cube; needs a shader package made with the translator's cube flags. Tekken 6's Azazel crystal body (port 823, tekken6-nx) |
| `REX_GM_SELF_HANDLE` (build define, 0) | Without a loader (an emulator running the NRO), a real handle to our own process is had over IPC for the guest window's mappings, for an emulator that refuses the pseudo-handle (Eden). Not tested on Ryujinx or a console, which run with the pseudo-handle (port 832, pes13-nx) |
| `pes13_renut_unmarked_vs_groups`, `pes13_renut_unmarked_ps_groups` ("0") | Float constant groups a game writes with no dirty mark are compared at each capture and marked by the delta chain (PES 2013's 2D draws took another pass's values). A game turns on its own groups after `renut_delta_layout_guard` (port 391) trips (port 834, pes13-nx) |
| `pes13_offscreen_scale` (false) | Render targets not shaped like the screen (not 16:9 within 1/16, or under 640x360) take the shadow maps' scale, so PES 2013's shadow pass and crowd atlases no longer mix scales. It changes the scale of targets a game draws (port 835, pes13-nx) |

## 29. The peer ports of 2026-12-18 (ports 910-947): the keys off

From evil_within-nx and MUA2-nx 0.5.0, and the upscale work of the same day. Each fixes or helps one game and is off here by the
rule above; a game that needs one turns it on in its own toml.

| Key | What it does |
| --- | --- |
| `audio_guest_threads_system_core` (false) | The game's XAudio submit / XMA kick thread on the system core at the mixer's priority (port 910, evil_within-nx) |
| `xam_content_resolve` (false) | XamContentResolve answers for installed content with a VFS path (\\Device\\ContentResolve); it changes which path a game takes for DLC it has (port 912) |
| `banjo_renut_dynamic_texture_rows_blocks` (false) | Dirty block-rows uploaded for block-compressed and mipped linear textures (The Evil Within's MegaTexture tables); a second function, off is the old code (port 920) |
| `renut_format_565_xenos` (false) | Unsigned 5:6:5 textures expanded with the Xenos' values into RGBA16: four times the memory (port 921) |
| `thread_semaphore_spin` (0) | A semaphore wait in the horizon waits build watches the count a few yields before it blocks: CPU for latency (port 932, mua2-nx) |
| `input_menu_combo_also` (empty) | A second button set that opens the game menu (port 934) |
| `mua2_fixed16_fp32`, `mua2_fixed16_snorm` (false) | 16-bit fixed-point targets as FP32 (twice the memory and bandwidth) or as SNORM16 holding the value / 32; MUA2 has them on (ports 938, 939) |
| `mua2_blank_frames_dump_seconds` (0) | After that many seconds of frames with no draw, every guest thread's call chain and its blocked waits, once (port 942) |
| `banjo_renut_composite_after_ps`, `banjo_renut_ui_follow_ps` (empty) | A composite that counts only after another shader's draw, and a final copy that follows the redirect to the display's resolution: per game (Katamari's toml sets both; port 947) |

`renut_mako_flat` (1/32) is on although NOT exact (MAKO Scaler's flat pixels take the bilinear sample, within twice the threshold of
MAKO's own result): the user asked for MAKO's four savings on by default (port 945). It acts only with `banjo_renut_upscale_filter`
6, which a player picks.

## 30. Hydro Thunder (ports 951-958): the keys off

From hydro-thunder-nx 92606f50 (2026-12-16). Each is a choice or a diagnostic, not exact, and off here by the rule above.

| Key | What it does |
| --- | --- |
| `renut_rcas` (false), `renut_rcas_stops` (1.0) | AMD RCAS sharpening of a frame shown one to one at the scan-out; costs about 0.8 ms of GPU on the Lite (port 952) |
| `audio_switch_mute_repeats` (false) | Two exact repeats in a row of a 256-frame PCM block (the guest mixer handing the output its last 1024 frames again) are muted with a short fade; a tone that really repeats every 1024 frames is muted too (port 953) |
| `audio_switch_buffer_log` (false) | Once a second at warning level: the Switch output's queue depth, missed reads, repeated blocks, saturation and device stalls (port 953) |
| `renut_report_pacing_only` (false) | The renderer's periodic report is only the frame-pacing and `[display]` lines, at warning level: for measuring pacing with `log_level = "warn"` (port 954) |
| `street12_present_after_submit` (false) | With `street12_present_two_refreshes`: the hold moves from before the submit to the queueing of the image, and a cap of two refreshes queues for the third refresh; about 8 ms more input latency, fewer long frame gaps at a race start (port 957) |

## 31. spacemarine-nx's switch (port 972)

| Key | What it does | Why it is off |
| --- | --- | --- |
| `spacemarine_renut_resolve_alt_cache` (false) | A resolve destination remade only because its host format changed (the same address, description, scale and size) is parked and taken back when its format comes round again (at most 16 textures, 48 MB). Space Marine: 227-1,096 remakes in 10 s on the console, R16F and R8G8B8A8 in turn. | Measured by its port only together with PGO + LTO and its other round-5 changes; it changes a resolve destination's life (hand-over, bound sets, the resolve pointers), not run here. A game whose census shows many `another host format` remakes turns it on and A/Bs it. |

Its other two ports are on: `spacemarine_renut_lut_tall` (port 971: the LUT copy-back also for a 64 x 1024 strip, only where a 3D fetch
was noted over the destination) and `SPACEMARINE_CARDS_DFORM_DERIVED` (port 973: fewer card marks, none on the stack).

## 32. Game-code idea 6, the reloads after calls (ports 975-977): on again

`SSASR_CALL_RELOADS` (environment, post_codegen) was off from port 975 to 977 on 2026-12-19: tools/call_reloads.py knew only
`sub_<ADDRESS>` calls, so a call of a named generated function wrote nothing as far as it knew (Banjo-Kazooie: Nuts & Bolts'
PC self-check: 4,650 wrong forwards at start-up, strtol's end pointer). Port 976 made the tool see every call
(`RENUT_CALL_RELOADS_NAMED`, on), and port 977 turned idea 6 on again by default at the user's word. `SSASR_CALL_RELOADS=0`:
not run. A port with named functions should still run its PC self-check (REX_STACK_FWD_VERIFY: 0 differences).

## 33. The 24 ports of 2026-12-26 (ports 988-1281)

The default is in brackets where it is not `false`.

**Kernel, threads and memory**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `switch_gm_test_holes` (0) | makes holes in the views on purpose so that `switch_gm_heal_holes` has work | a test only |
| `switch_lazy_commit_min_mb` (0) | commits of at least this size get their memory at the first touch | running out of memory then ends the game at some later access instead of failing the allocation, and a first touch costs a pause; only games with huge blocks need it |
| `memory_stacks_top_down` (false) | stacks from the top of their range | every stack's address changes; only a game with a block over 768 MB needs it |
| `switch_spin_hint_every` (1) | one in N spin-wait hints yields | timing; right for Cars 2's loops (100), wrong for loops with one hint a look (Katamari's), which would keep their core N looks longer |
| `switch_smart_nap` (false) | Sleep(0) yields, then naps until progress | timing; measured by its author in one game only |
| `switch_yield_exempt_limit` (0) | threads exempt from the yield backoff sleep after this many quick yields after all | timing; a rescue for a game whose exempt thread starves another |
| `kernel_critsec_max_spin` (0) | cap on a critical section's spin count | timing; the game's own count is what the 360 uses |
| `switch_timer_thread_priority` (0) | the timer queue thread's priority (0x2C-0x3B) | timing; one game's fit |
| `guest_thread_priority_raise` (0), `guest_thread_priority_raise_max` (16) | guest threads the game raised by up to _max run this much higher on the host | timing; can starve others |
| `guest_frame_chain_priority` (0) | threads that wait on or release the main thread's semaphore run higher meanwhile | timing; one game's fit |
| `thread_self_close_min_age_ms` (0) | a thread that closes its own handle younger than this waits first | timing, and only some games (Unreal Engine 3) have the race |

**System, controllers, sound and files**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `stfs_contiguous_check` | walks the hash chain of contiguous package files as well and logs a difference | a test: it takes the time port 1014 saves |
| `xam_relaunch_by_system`, `xam_relaunch_test` | a title's relaunch through the system; the test does one after so many seconds | nobody has confirmed it on a console |
| `masseffect_io_cache_mb` (with `_block_kb`, `_ahead`) | a cache of blocks read from the card, with read-ahead | memory the game may need; no gain measured in the base |
| `input_switch_latch_presses` | a tap between two of the game's reads is kept for the next | already off (port 695); a tap can arrive a frame late |
| `input_menu_combo_hide_shoulder` | the shoulder that completes the menu combo is kept from the game | LB and RB held together would never reach the game with an L + R combo |
| `input_poll_reuse_us` | a second controller read within so many microseconds, in the same frame, gets the first one's answer | a timing change: the input can be that much older |
| `input_stick_outer_ring_pct` (100) | a stick's last few percent count as full | it changes how the sticks feel: a player's or a game's choice |
| `xma_unstick_ms` | a voice that waits for output nobody can make is told that its buffer has finished | a guess about a game that hangs (250 for Need for Speed Most Wanted) |
| `audio_switch_late_fill_ms` | an output buffer waits up to so many ms for the game's late frames | adds that latency after a late mix, not heard on a console yet (32 is the peer's value) |
| `audio_xma_kick_thread_priority`, `_cores` | the game's thread that kicks XMA contexts runs above the game threads, on given cores | changes the game's own scheduling: per game |
| `io_image_mount_probe` | NtDeviceIoControlFile 0x24400 answers success | what the console answers is not known; Tekken 6 wants it |

**Game code**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `app/config/guest_order.txt` (none) | adds the lwsyncs the A57 needs at listed places | a list per game; nothing measured for Katamari |

**Render targets and resolves**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_surface_trim_width`, `renut_surface_trim_height` | render targets at the size the game uses (from:to lists) | a game's own sizes: wrong for one that uses the extra columns or rows. Not guarded: a view of the same EDRAM in another layout that reads the columns taken off |
| `renut_surface_trim_save` | a save of the whole surface into a texture of its size keeps the trim | right only for a game that copies the texture back texel by texel and reads it nowhere else |
| `renut_present_16_9` | the frame shown as 16:9 whatever its size in pixels | wrong for a 4:3 frame (640x480) |
| `renut_shadow_follows_scene` | shadow maps at the 3D's scale above 720 lines | not the game's picture, and more GPU time |
| `renut_dynamic_spike_ms` | two slow GPU frames take dynamic resolution to its lowest step | the resolution drops visibly at short spikes |
| `renut_depth_resolve_skip_unread_1x` | unread depth resolves of single-sampled targets left out | not exact in principle: the first read finds the target's content of that moment |
| `renut_dynamic_code_per_step` | no more heights than scale codes | a coarser choice of heights, more memory held |

**Drawing**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_occlusion_last_known` | a count not in yet: the query object's last one | Unreal pools its query objects: another object's count, something in view hidden for a frame |
| `renut_occlusion_wait_us` (0) | occlusion answers wait for the GPU, a budget a frame | timing, per game (Enslaved-NX: 60000) |
| `renut_kick_draws` (0) | the renderer kicks every N draws | timing, per game (Enslaved-NX: 300) |
| `renut_index_copy_at_draw` | indices copied at the game's call | a copy at every indexed draw that other games do not need |
| `renut_up_index_cache_verify` | a found index list made again and compared | a test |
| `RENUT_INTERPOLATOR_POSITION1` (define; there since 382) | POSITION1 as an interpolator, now through the geometry shaders too | re-keys every shader |

**Need for Speed: Most Wanted 2.0**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_readback_early` | small resolve readbacks in guest memory as soon as the GPU has finished their frame | the same bytes, but when the game sees a new value then follows the GPU's speed from frame to frame; for a game that waits for such a texture |
| `renut_clear_repeat_keeps_zcull` | a repeated depth clear is sent when its target was not bound all along | a large depth clear is a full-bandwidth write; needs the console A/B (1010) |
| `renut_zcull_clear_at_bind` | a cleared depth target is cleared again when its pass binds it | the same (1011) |

**Shaders and the shader cache**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_gpu_pending_seed_compute` | seeds a memory export window from a pending one by compute, not between two full barriers | changes how the GPU's work is ordered; its gain (9.1 -> 3.2 full barriers a menu frame) was only counted in an emulator. Needs a console A/B |
| `renut_dksh_in_memory_mb` (0) | the DKSH cache file read whole into memory at the start, up to this many MB | holds the memory while the game runs (115 MB in Tekken 6) |
| `RENUT_RECOMP_DOT_ORDER` (env, XenosRecomp) | a dot product's lanes in one order | neither order is the console's own sum; new keys for most vertex shaders. For a game whose passes flicker against each other |
| `RENUT_RECOMP_QUAD_GRADIENTS` (env, XenosRecomp) | gradients of fetches in branches taken for the whole quad | new keys for every pixel shader it touches, explicit gradients are more work (not timed). For a game whose picture shows it |

**Showing the frame, frame generation, the menu**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_lsfg_skip_overlay_presents` | Overlay-only presents take the usual path | The picture is the same either way, and each stall costs a drain and LSFG's first frames after it |
| `renut_lsfg_present_cores` | The cores of LSFG's present thread | No gain was measured, and which cores are free is each game's own |
| `display_sync_catch_up_ms` | Frames keep places on the refresh grid (12 in Enslaved-NX, 16 in Street12-NX) | Changes the pacing; up to that much more input lag while a scene is heavy; needs banjo_display_sync |
| input_minus_hold_ms, game_menu_jump_row | Minus held opens the game menu at a row | A short press of minus then reaches the game only when it is let go |

**Forza Horizon**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_deko3d_uam_step_rescue` (false) | uam spills a few registers to come under the next step of 8 (port 1205) | the same pictures, but no gain was measured by fh1-nx or here; the code grows by up to a sixth; it needs another DKSH cache |
| `renut_dynamic_frame_aware` (false) | dynamic resolution also counts frames missed while the GPU is inside its budget (port 1224) | changes when the resolution steps; measured by fh1-nx in one game |
| `renut_dynamic_pixel_share` (100) | how much of the GPU's time follows the number of pixels (port 1224) | 100 is what the base assumed; a game's own number is in its log ("following the pixels"); FH1's races 35 |
| `guest_alertable_zero_sleep_us` (0) | a loop of SleepEx(0, TRUE) sleeps this long a turn (port 1227) | timing; for a game whose profile shows such a loop (fh1-nx: 200) |
| `renut_deko3d_tiled_passes` (0) | Maxwell's tiled caching from this draw of a large pass with depth on (port 1229) | nobody has a number for it alone; the whole-list form was faster in one game and slower in two. For the console to say (8) |

**Mafia II**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `kernel_critsec_barging` | critical sections by address (or `*`) taken without the kernel's hand-over (no lock convoy) | the 360 hands the lock over in the order of arrival; named per game, the log names candidates |
| `kernel_poll_waits_object` | a thread that only polls one kernel object waits on it for up to 1 ms | timing: a loop that also watches memory would look once a millisecond; A/B 1000 |
| `kernel_poll_no_yield` | an empty zero-timeout wait does not yield the core | timing: a loop that only polls would keep an equal-priority thread off the core; A/B 1001 |
| `renut_pcf_gather` | a hand-written shadow filter's four point taps are one texture gather (deko3d) | not the same bits within 2^-12 of a texel's edge, and Maxwell's gather rounding is taken from its documentation, not checked on the console |
| `renut_resolve_cond_copy` | copies of left resolves that nobody read before the next one are left out on the GPU | exact by construction, but indirect draws are new to this renderer: turn it on once a console run with `renut_resolve_cond_copy_poison` shows no magenta |
| `renut_resolve_cond_copy_poison` | test: such a copy's texture is filled with magenta instead | a check, never for players |
| `renut_handover_cover_diag` | logs what the full-screen proof says of every small draw | a diagnostic |
| `renut_restore_exchange` | a pass that only copies a saved picture back over its whole target gives the target its earlier image instead of being drawn | no game here has shown such a pass, and it only pays with `renut_resolve_cond_copy` (off): without it the texture's copy is drawn at the target's next draw, which costs what was saved |
| `renut_unseen_passes` (port 1538) | the blurs of a depth of field are drawn only in the tiles where the mixing pass takes anything of them (nowhere at all when its strength is 0, port 1549) | a trial, not run on the console yet. The same pixels: a blurred texture read again in a later command list has its blurs drawn then (port 1730) |
| `renut_diag_unseen_poison` (port 1538) | a test of `renut_unseen_passes`: its blurs' targets are filled with magenta first | a check, never for players |
| `renut_diag_unseen_replay` (port 1730) | a test of `renut_unseen_passes`: its chains are drawn whole, and one in some ten frames once more in a later command list from what was kept of it; the log says how many bytes differ (0 expected) | a check, never for players |
| `renut_draw_into_swap_image` (port 1546) | the pass whose picture is presented is drawn straight into the display's image (handheld, one to one, no gamma ramp, frame generation or overlay); the present copies nothing | a trial, not run on the console yet: the same pixels, but the display is asked for its next image a pass earlier |
| `renut_diag_blend_exact` (port 1543) | asks the GPU once, at start, whether blending at a source alpha of 1 writes the bits of a plain write, and what it costs | a check, never for players: about a second at start |
| `tools/maskgate_shaders.txt` (list, empty) | pixel shaders whose masked work runs in a branch on the mask | faster only where the mask is often 0 (mf2_nx: four of six lights slower); a game lists a shader after a console measurement |
| `renut_wait_trace_s` (0) | one second of the guest's waits in the log, N seconds after the first swap | diagnostic |
| `renut_watch_critsec_sites` | the section of prototype_watch_critsec by thread and call site every 10 s | diagnostic; adds clock reads inside the section |
| `renut_gpu_untile` | large tiled texture levels untiled by a compute shader | exact, but its GPU time during loads is not measured on the console, and the base's CPU path is already faster than the peer's was; A/B 1008 |
| `renut_gpu_untile_verify` | the CPU's rows compared with the GPU's | diagnostic, slow |
| `app/spin_waits.txt` (list, empty) | a polling loop of the game sleeps on the word it reads | which loops wait for another thread, and whether they wait long enough for a sleep to pay, is the game's matter |
| `audio_output_thread_cores` (0) | the audio output thread's cores | which core has the room is the game's matter |
| `audio_diag_stalls` | gaps, shortfalls and silences of the game's sound in the log | diagnostic |
| `renut_half_targets_full` | half-size targets at the console's size while the 3D is smaller | costs GPU time; only a game with such a pass needs it |
| `renut_kept_targets_frames` (0) | unused render targets kept by frames, not 250 ms | while a game shows no frames nothing is given back; the peer keeps it off too |
| `renut_diag_cpu_spike_ms` (0) | a CPU stall on demand | diagnostic |
| `renut_callbacks_thread` | GPU callbacks on a thread of their own | one more thread, and the callback runs beside the game's threads; only for a game that hangs without it |

**Max Payne 3**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_restore_stencil_by_depth` | the restored stencil taken from the depth's range | the values are a game's own (Max Payne 3: 7F:FF) |
| `renut_square_depth_1x` | square depth targets are not scaled with the scene | the shape says shadow map in one game, not in all |
| `switch_thread_name_trampoline` | threads named by the function behind an engine's trampoline | needs the game's address (Max Payne 3: 82C65A78). Names only |
| `banjo_hot_poison_regs`, `banjo_hot_poison_hooks` | narrow a poison run | diagnostics; empty is everything, as before |
| `kLateDestroyTypes` (constexpr) | Destroy's types 10-12 | the sizes hold for XDK 2.0.21076 only |

**Tools, the generator and the build**

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_deko3d_files_folder` | deko3d's shader files in another folder than the NRO's | empty: for test builds only |
| `renut_heap_snapshot_every` | counts the Switch's heap by size and class every N memory reports | a measurement: every thread that allocates waits for the walk |
| `renut_wait_dump_s` | lists the blocked guest waits every N seconds | a diagnostic: fills the log |
| `renut_hot_guard_patience` | the guard re-reads a repeated difference up to N times | a diagnostic of the verify runs (20 there); each look costs a millisecond |
| `switch_read_fault_census` | counts the read faults by site | a diagnostic; it was off when nothing defined it |
| `vmx_cmpb_nan` (known key, new text) | vcmpbfp's bits for a NaN | works since port 1153; off for speed, as before |

`renut_depth_resolve_late` (port 1281) is on since its console test of 2026-12-27 (GPU -0.97 ms a frame in Beautiful Katamari's hub, -5.9 %).

`renut_lsfg_light` (port 1210) is on at the user's word, though its picture is not exactly the whole chain's. `guest_network` stays off, so port
1034 acts only in a game whose toml turns it on. Port 1001's repair is inside `kernel_critsec_direct_futex`, which stays off as it was.

`thread_event_pulse_exact` (above) is also worth a test when PulseEvent alone comes in the hundreds a second: Web of Shadows (smwos-nx,
2026-12-21) pulses 216 times a frame from its job dispatcher, and the base's own pulse sleeps about 0.09 ms on Horizon each time, 19 ms a
frame. Its console figure, 16.9 to 21.8 fps, also had PGO, LTO and dynamic resolution in the same build.

## 34. PES18-NX (ports 1300-1322) and port 1292

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_row_alias_any_rows` (port 1308) | Samples the first rows of an image through an alias with fewer rows of tiles instead of copying them | Ryujinx shows such a texture black; no console run in the base. On in PES18-NX |
| `banjo_deko3d_command_stage_priority` other than 0x2E (port 1310) | 0x2B lets the command stage have core 3 back at once | A timing change next to the sound's threads; measured by PES18-NX only. A/B 1016 compares the two in one run |
| `display_sync_margin_ms` (port 1311) | 8: a 60 cap's images are ready 8 ms before the refresh | Changes pacing and adds input lag; for games held at 60 by the cap |
| `input_joycon_sideways_shoulders` (port 1312) | SL / SR are LB / RB, the two end buttons LT / RT | Changes the controls players know |
| `switch_thread_priorities_until_read` (port 1313) | Named raised threads go back to 0x3B at their first file read | A game's own thread addresses; empty: none |
| `renut_late_frame_waits_ms` (port 1315) | 30: logs what each frame of 30 ms or more waited for | A diagnostic |
| `renut_diag_ps_state` (port 1317) | A pass without its depth, colour or stencil writes | A measurement: the picture is wrong |
| `menu_hidden_rows` (port 1318) | Keys whose rows the menu leaves out | A port's choice; empty: every row |
| `switch_transient_fault_repair` (port 1292) | A page that keeps faulting although the kernel lists it as writable has its permission taken away in part and given back, so that the kernel writes its entry again | Never met on the console since; the report comes without it |

## 35. Table Tennis's switches (hand-off of 2026-12-27)

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_smaa_after_last_strip` | SMAA, FXAA and the upscale wait for the last draw of the composite (they run before the frame's next draw with another pixel shader) | For a composite drawn in strips (Table Tennis: 8). In a game that draws its composite once it only moves the pass; a frame that draws nothing after its composite gets none |
| `renut_declaration_kept_reference` | A vertex declaration starts with one reference more, which Renut keeps | For a game whose own code holds an inlined copy of Release (Table Tennis's crash in the character select). A declaration the game lets go of is never freed: a leak in a game that makes them all the time |

## 36. FSR 3.1 (ports 1340-1346)

| Key | What it does when on | Why it is off | Measured | Who turns it on |
| --- | --- | --- | --- | --- |
| `banjo_renut_upscale_filter` = 7 (ports 1340-1344, FSR 3.1) | A temporal upscaler in place of the spatial ones | A choice of the player's, not an exact change: it jitters the scene and keeps a history | 60 % of the original's GPU time on the console (6.24 against 10.39 ms in Beautiful Katamari's hub, GPU at 691 MHz; 11.69 against 19.11 at 461), and far more than MAKO's 1.50 | none; the player, in the menu |
| `renut_fsr3_original` (port 1340) | FSR 3.1 by the original compute passes | A reference for the picture and the price | **Slower**: 19.1 against 11.7 ms on the console (port 1341) | none |
| `renut_aa_handheld` / `renut_aa_docked` = "TAA" (port 1866) | Anti-aliasing over several frames, in place of MSAA, SMAA or FXAA | A choice of the player's, not an exact change: it jitters the scene and keeps a history | about 1.5 ms of GPU time a frame at 691 MHz (Beautiful Katamari's hub, 1280x720), as much as SMAA, and 0.6 ms of CPU time over all threads | none; the player, in the menu |

## 37. Timed on the console on 27 December 2026: nothing gained

Standing still in Beautiful Katamari's hub, against the same build without it.

| Key or build option | What it does | Measured |
| --- | --- | --- |
| `RENUT_HOT_ALIGN64` (CMake) | The copied guest functions and their loops start on 64-byte lines (from the Demon's Souls port's notes) | Main thread +0.04 %, draw -0.47 %, render +0.95 %, all threads +0.14 %; the program is 520 KB larger |
| `renut_vertex_chunk_kb` other than 16 (port 1105) and `renut_gpu_pending_seed_compute` (port 1145), both at once | 4 KB of a vertex stream converted at a time; a new export window's seed copied by compute | Main -0.95 %, render -1.1 %, all -0.29 %, GPU +0.36 %: within the spread of two starts of one build. The defaults stay |
| Core 0 to the main thread alone | The other game threads and the run-ahead helper elsewhere | No gain; not in the base |
| Two more sets of prefetch rules for the object walk (A/B 638, 639) | Lines asked for further ahead | Main +0.39 % (90 %: -0.07 to +0.84) and 0.0 %; not in the base |
| `renut_alpha_proof` (port 1547) | A draw that writes depth or stencil and none of whose pixels can fail its alpha test uses a pipeline without the test. | GPU -0.075 ms, render thread **+0.685 ms (slower)** a frame, 11 pairs: more CPU time than it saves on the GPU |

## 38. Drawing without a render thread (port 1800)

| Key | What it does | Why it is off | Speed | Who turns it on |
|---|---|---|---|---|
| `renut_direct_verify` (port 1800) | With it, the renderer's copy of the device is compared with the device after each draw's one pass; differences are logged. | A check | Slower | Checks only |

## 39. SvR2007-NX (ports 1760-1770, 1950-1953)

| Key | What it does | Why it is off | Speed | Who turns it on |
|---|---|---|---|---|
| `renut_half_size_layers` | (port 1767, text only) half-size smoke, fire and pyro | not the same picture; the game it came from gave it up because its fog blinked. Port 1953 removes one cause of that, nobody has looked at it since | Not timed | Nobody |

## 40. splatterhouse-nx, juiced2-nx and brazuca-nx (ports 2000-2057): the keys off

| Key | What it does when on | Why it is off |
| --- | --- | --- |
| `renut_wake_priority` (port 2045; 0, 57 to try) | the frame's own waits at a higher priority | about three kernel calls a wait, untimed; nothing to gain where the cores are not full. For a game with single long frames on full cores |
| `log_keep_runs` (port 2048; 0) | how many runs' logs stay on the card | it deletes files |
| `bad_call_skip_sites` (port 2049; empty) | calls of a null pointer passed over, by return address | one game's, and it hides a fault |
| `readback_resolve_filter` (port 2055; empty), `readback_resolve_log` | which resolves the emulated GPU reads back | one game's; for reference pictures |
| `RENUT_RSQRT_AB` (CMake, port 2044) | both forms of `vrsqrtefp` in one program (A/B 1351) | for a timing build alone |
| `f3_resolve_lock_readback` (port 618) with port 2024 | see section 14 | with it on, a resolved picture that a lock has read back counts as written by the CPU: its texture is made from memory, at the console's size (docked it was larger) |
| `renut_cmaa2_edges_without_blue` (port 2063) | CMAA2 finds its edges by red and green alone, a third fewer reads | not the same picture: 0.2 to 0.6 % of Katamari's pixels differ by more than 4 levels of 255 |
| `renut_deko3d_uam_kill_first` (port 2010) | a pixel's discard first in its shader | 5 of 60 shaders need 8 registers more, and `vivapinata_shader_earlykill` does most of it |
| `renut_deko3d_uam_zero_skip`, `renut_deko3d_uam_zero_skip_fetches` (port 2011) | work that is multiplied by zero is skipped by a branch | untimed; the fetches' form is right for maps with one level only |
| `renut_taa_marks_check`, `renut_taa_marks_out` (ports 1976, 1978) | paint what TAA takes for moving; take its marks out of the stencil at once | diagnoses: the first is not the game's picture, the second costs what the marks save |

## Keeping this page

When a port reports that a key breaks its picture (with a comparison against the reference), its default goes to false
under the rule above, it gets a row in section 1 and in docs/ultimate-fixes.md, and the port that needs it is told to
set it in its own toml. A switch measured slower on the console goes in 3a with its numbers. A fix or accuracy option
taken from another port and left off at the user's word goes in section 5, with what it fixes and in which game.

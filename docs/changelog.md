# Changelog

One entry per port of the ultimate base, by number. Each port's full row (its source port and commit, the evidence,
how it was tested here, its switch) is in [ultimate-fixes.md](ultimate-fixes.md); the switches that are off by
default are in [off-by-default.md](off-by-default.md).

Ports 1-43 are the first round: the universal fixes of the other ports' renderers, sorted by area in the README's
"What's in it" table and listed in ultimate-fixes.md. From port 44 on:

- On the console the base first cost Ridge Racer 6 4.1 ms of GPU a frame against its own build, at the same frame rate
  but with no headroom left. Port 44 gives 3.2 ms of it back (its game passes at its own build's times), and port 45 (the
  depth decompress only for a read) 0.5 ms more. 0.4 ms, in the game-gamma ramp's present, is still open.
- Port 46 (sasrt-nx, from a console crash) puts the SDK's input system under one lock: a game that reads its
  controllers from more than one thread could free the device list twice.
- Ports 47 and 48 (rr6-nx) take the locks out of Renut's object lookups and shorten the guest clock's read. On the
  console they took Ridge Racer 6's drawing thread from its limit (42-48 fps while racing) to 60 fps with time to spare.
- Port 49 brings sasrt-nx's three GPU rounds (45 items, each with its own key and A/B target). In Ridge Racer 6 they
  take 0.4-0.9 ms of GPU a frame (13.6 -> 13.2 racing); in sasrt-nx's game 68 -> 47 ms. The optimiser passes act once a
  game's shader package and DKSH cache are made again.
- Port 50 is sasrt-nx's fourth GPU round: memexport draws drawn with the rasterizer off no longer go through the
  point-sprite geometry shader, and their export windows are read from the constant buffer. sasrt-nx's game went from
  46.6 to 38.8 ms of GPU a frame; games without memexport draws (Ridge Racer 6) are unchanged.
- Port 51 is sasrt-nx's fifth GPU round (its pixel-identical items): a texture fetch's sign, gamma and exponent
  conversions become constants of the draw, so each pixel shader keeps only the conversions its textures use (sasrt-nx:
  -3.9 ms of GPU a frame; Ridge Racer 6, whose fetches are nearly all plain, flat). It also fixes the DKSH cache tool,
  which read the pipeline list 4 bytes off since the first round.
- Port 52 is what was left of sasrt-nx's changes for any game: dynamic resolution that steps down only when the GPU, not
  the CPU, holds the frame (and any range on the Switch), SMAA after a composite with more than one target, the depth
  restore's whole clear, and a 1 s grace before a controller HID reports absent is disconnected for the game.
- Port 53 makes the CPU time a frame the game thread's own work: the frame cap's sleep and the display pacing's wait
  count as waits, so the FPS overlay's CPU figure and port 52's dynamic resolution see the game's real load.
- Port 54 is sasrt-nx's render-thread round: the EDRAM depth restore's source found from each depth target's own few
  candidates instead of two scans of every target a draw, memory-export seeds written into CPU-cached memory, two
  per-draw counters inlined, and A/B lines that give draws a frame and microseconds a draw.
- Port 55 is feedingfrenzy2-nx's SDK fixes: controllers 2 to 4 sign in as guests when a game opens the sign-in screen,
  players 3 and 4 get their own button maps, the leaderboard calls fail safely, the exit no longer crashes, freed memory
  reads as zeros when it is used again, and five opt-in VMX accuracy keys for the code generator.
- Port 56 is mk9-nx's fixes and ds3-nx's polling back-off: faster physical allocations at loads, fallbacks for a rare
  boot hang, audio that keeps going when the output stalls, a fix for huge stray triangles, one-pass shader compiles
  while a draw waits, the first controller to press Start as player 1, and polling threads that sleep instead of
  spinning a core.
- Port 57 is ds3-nx's SDK fixes: the time a console spends asleep or at HOME no longer reaches the game as one huge
  frame, package reads are one at a time, XMA audio no longer replays sound it has played, modules are found by file
  name when a game remaps its paths, and multi-disc games can take the disc swap over.
- Port 58 is SASRT's memory round: a governor that watches the Switch's free memory and gives caches, idle render
  targets, kept thread stacks and GPU memory back before it runs out (SASRT's docked races went from crashing to
  1,080-1,220 MB of CPU-side heap in use, from 1,526), and the fix for a pipeline shortcut that could draw with the
  previous draw's specialised pipeline (SASRT's broken octopus).
- Port 59 turns controller rumble on by default (the game's own vibration, HD rumble on the Switch's controllers;
  `input_rumble = false` turns it off) and brings two small fixes from LostOdysseyRecomp: texture descriptors made once
  per view, and multiple-object waits without heap allocations.
- Port 60 takes port 56's first-press player swap back out (`input_first_press_is_player1`): the players follow the order
  the controllers connected in again. Ridge Racer 6's Multi Battle found no second controller with it.
- Port 61 lets a game file sit on the card packed as `NAME.lz4b` (LZ4 in 256 KB blocks), read as `NAME`. The ultimate
  installer packs the files a port names; Katamari's archives go from 2.1 GB to 0.9 GB.
- Port 62 stops a release NRO with the web installer's shader package beside it from logging a false "no GLSL package"
  error.
- Port 63 keeps port 04 (a slot after SetTexture(NULL)) to fetches of the same data, so a resolve's texture is not remade
  for other data (Viva Pinata: 64 "[flash] ... dropped" lines in a 200 s run, now none).
- Port 64 is sasrt-nx's GPU hang fix: with dynamic resolution, a texture over a depth resolve is made again when its size
  no longer matches, and image copies and resolves never write past an image.
- Port 65 makes a thread blocked on an event sleep on an address on the Switch, so a woken thread no longer holds the
  event's mutex before it runs (SASRT's main thread spent 5.6 % of its time waiting there; now 0 %).
- Port 66 fixes the PC build's intermittent crash at start in the FPS overlay (the app's dialogs drew before Renut's overlay
  had begun its first frame).
- Ports 67-69 are blur-nx's fixes: the replay inheritance no longer reads and writes past its bit array (67), XenosRecomp
  translates vertex shaders with two bindings (68), and a new port's first builds and runs no longer stop at the path
  wizard, a missing generated/hot, switch_shaders.ps1's stderr or a stale PCH (69).
- Port 70 lets machine copies take in functions with guest atomics (sasrt-nx): each atomic stays as it is, and the guard's
  comparing forms stop before it. A game gets more copies when it remakes its bulk list; retrain its PGO profile after.
- Ports 71-74 are sasrt-nx's machine-copy round, every optimisation on: the SDK's small helpers forced inline and
  setFromMask in NEON (71); VMX's estimates and multiply-add in their faster AArch64 forms, not bit-identical but no
  further from the 360 than before (72); NEON idioms of the generated code (73); and ten copy-generator ideas (74).
  The copies' code changes: retrain a game's PGO profile after them.
- Port 75 is sasrt-nx's renderer formats batch: 2_10_10_10 in the console's own 10:10:10:2 layout, EDRAM formats 10
  and 12 no longer RGBA8, 32-bit float textures point-sampled, and a log of the formats a session makes.
- Port 76 is blur-nx's renderer fixes (keys 211-221): EXPAND / FLOAT resolve aliases, partial resolves that keep
  their destination, occlusion queries answered (a game hooks its own GetData), stack-held surface headers, the
  resolve exponent bias, the EDRAM inherit and more; Viva Pinata's fade mask to recheck (key 218).
- Port 77 is the rule for keys that break a game's picture: off in the base by default, on in the toml of the game
  that needs them (Blur's 218 and Halo 3's replay inherits so far). docs/off-by-default.md lists every switch that
  is off by default, why, and what is known of its speed.
- Port 78 builds the machine copies' guard forms only into guard / verify builds (Katamari's Switch NRO 11 MB
  smaller; tools/build_switch_guard.bat for a Switch guard build), and makes tools/switch_hot_bulk.py leave small
  copies out of a remade bulk list.
- Port 79 keeps emptied render-target memory blocks for the next targets (sasrt-nx: a dynamic-resolution step
  no longer makes ~33 blocks in one frame; its worst frames per window 108 -> 59 ms).
- Port 80 lets a submit clean the upload ring's range in progress itself instead of waiting for the cleaner thread
  (sasrt-nx: no more 280-350 ms render-thread waits at its race start).
- Port 81 puts the machine copies in place of their generated functions on the Switch (sasrt-nx: no hooks, the copies
  inlinable, its game thread 4 % faster and the NRO 4 MB smaller); their keys, the guard and A/B 70 need a hooked
  build (tools/build_switch_guard.bat, IN_PLACE=OFF, the PC), and the in-place form has its own PGO profile
  (pgo-inplace/). sasrt-nx's guide to hand and machine optimising is
  [docs/hand-and-machine-optimising-guide.md](hand-and-machine-optimising-guide.md).
- Port 82 adds sasrt-nx's GPU rows 1, 2 and 4, marked untested (exact by construction; a 10 s log line counts
  what each one did; Katamari hits row 1, with the same frames on and off). Port 83 adds
  tools/profile_breakdown.py (a console stack profile per thread, against the build's map).
- Port 84 turns the bulk copies' link-register elision off by default (vivapinata-nx's guard found it
  differing between a copy's two forms).
- Port 85 takes blur-nx's vector-lane reads: an `stvewx` / `stvehx` lane picked by its address is read from
  the register instead of through the stack (the A57 cannot forward that load); a start-up self-check
  and an SDK test check every lane. input_script takes LT and RT.
- Port 86 turns Blur's EDRAM inherit (key 220) off by default: on the console it drew garbage tiles over Viva
  Pinata's title (blur-nx turns it on).
- Port 87 replays a command buffer a game runs once per predicated tile once for every tile
  (vivapinata-nx's tiles once: -3.74 ms of GPU a frame in its garden on the console).
- Port 88 skips or copies a multisampled resolve of a target unchanged since its last resolve
  (vivapinata-nx: two of its four 2D-engine blits a frame gone, -0.14 ms of GPU).
- Port 89 puts the SDK's OBJECT libraries (audio, core, file system, input, UI) in the Switch LTO and
  PGO too, four files kept out (sasrt-nx: process CPU -0.7 %, render thread -1.9 %).
- Port 90 takes blur-nx's CPU batches 1 and 2: vector conversions, shifts, prefetches and zeroing in
  fewer instructions, grouped card checks, NoteSetWords and the XMA sweep faster (blur-nx's console:
  16.6 -> 18.3 fps). Two of them change the code generator: run a code generation
  (`tools/codegen.ps1`) and `python tools/post_codegen.py` after it.
- Port 91 applies the game's gamma ramp at scan-out from a table (two fetches a pixel instead of three;
  vivapinata-nx: -0.60 ms a frame), port 92 simplifies the fetches through sampler index + k
  (tools/deko3d_glsl_opt.py's samplerk: a shader package made again takes it).
- Port 93 takes sasrt-nx's exact items from its batches C and D the base has the code for: the critical
  section's leave as a raw export, replay and capture prefetches, the render scale's factor and
  coordinates without divisions, pooled held exports.
- Port 94 takes vivapinata-nx's shader round: the fetch folding on vertex shaders too, a fetch's texel step at
  1x without its scale chain, the vertex fetch types for every draw (vivapinata-nx: -8.13 ms of GPU a
  frame with port 92). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 95 (from vivapinata-nx) makes Renut's early alpha test optional per game (`vivapinata_shader_noearly`, off;
  A/B 151 on the console says which shaders gain, tools/noearly_keep.txt keeps the others' test). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 96 rounds the single-precision fused multiply-adds (fmadds and kin) once, as the Xenon does, instead of
  a double fused multiply-add rounded again to single; chains stay in float registers (blur-nx: CPU 190 -> 184
  ms a frame). On by default (CMake BLUR_FMADDS_SINGLE); it needs the code generated again (tools/codegen.ps1,
  then tools/post_codegen.py).
- Port 97 turns pacman-nx's vblank display sync off by default (`pacman_vblank_display_sync`): it fixed
  pacman-nx's input lag at full speed but cost blur-nx 15-18 % of its frame rate at 18-21 fps with no latency
  gain. A game at the refresh rate that wants it turns it on in its toml (docs/off-by-default.md).
- Port 98 fixes the specialised pipelines in an in-run A/B's off half (A/B 15-17): each draw made a job it
  never matched (vivapinata-nx: 153 thousand jobs in 13 minutes, the off halves at 1.5-10 fps).
- Port 99 (from vivapinata-nx) moves a pixel shader's final alpha test up to right after what it needs, so a
  discarded pixel skips the colour arithmetic (`vivapinata_shader_earlykill`, on; the same pixels). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 100 (from dishonored-nx) declares `invariant gl_Position` in every vertex shader, so depth-equal passes
  drawn with different vertex shaders cover the same pixels (Unreal Engine 3's bright silhouette edges). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 101 (from dishonored-nx) converts only the committed part of a vertex stream or fetch copy and zeros the
  rest, where a range past the game's allocation faulted the render thread (Switch).
- Port 102 (from dishonored-nx) lets XenosRecomp translate a vertex shader that exports to an interpolator its
  table does not list (an assert or a crash before). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 103 (from dishonored-nx) applies the guest core layout from each thread at its own next wait instead of
  re-masking running threads, the cause of the first-Swap hangs that keep `banjo_renut_core_layout` off.
- Port 104 (from dishonored-nx) watches a tiled texture uploaded with an all-zero level until the game streams
  its data in, then uploads it again (Dishonored's black walls and heads at a distance).
- Port 105 (from dishonored-nx, sa2-nx's) feeds Renut's render thread from a lock-free ring instead of a vector
  under a mutex (`dishonored_renut_lockfree_queue`; sa2-nx: the queue's locks 0.83 -> 0.18 ms of the game thread).
- Port 106 (from dishonored-nx) clamps a pixel shader's output into a 7e3 target to the 7e3 range, as the Xenos
  stores it (`dishonored_renut_clamp_7e3`; constant 990, sasrt_words[7] bits 28-31). Take it with a shader package made again (tools/switch_shaders.ps1).
- Port 107 (from blur-nx's CPU batch 3) reads dcbz's block check once, rounds frsp with one range test and
  uses the plain single-precision forms where both operands are proven single. Take it with a code generation.
- Port 108 (from blur-nx) stops leaf_dead_stores counting functions named only in the promotion and draft lists
  as address-taken, so their copies write back only what callers read.
- Port 109 (from blur-nx) adds `switch_thread_priorities` and `switch_thread_cores`: per-thread host priorities
  and core masks by thread name, for A/Bs (empty by default).
- Port 110 (from blur-nx) makes a mutant released before its native object exists fail as not owned instead
  of crashing.
- Port 111 records blur-nx's batch 3 notes: the XMA frame cache size per game, and the two PGO options it
  tried and does not use (docs/building.md).
- Port 112 makes each guest thread's host stack 8 MB by default (16 before; `switch_guest_stack_mb`: a game
  with a deep recursion sets 16 in its toml).
- Port 113 (from vivapinata-nx) makes difftest_game.py read `--cbset`, adds `--texalias` / `--texcopy`, and
  removes each run's temp folder when it ends.
- Port 114 (from vivapinata-nx) adds `renut_gpu_profile_counters`: pixels shaded and Zcull's words beside each
  GPU profile line (deko3d, off).
- Port 115 (from vivapinata-nx) can leave out multisampled depth resolves nothing reads until something does
  (`vivapinata_depth_resolve_skip_unread`, off: not exact in principle).
- Port 116 marks Katamari's `disable_msaa` as not read (`msaa_level` sets the samples).
- Port 117 takes a home-network address out of `log_network`'s help text.
- Port 118 makes MSAA off (`msaa_level` 1) and SMAA on (`banjo_renut_smaa`) the base's defaults; a game lists its
  final composite shader in `banjo_renut_smaa_after_ps` for SMAA to run.
- Port 119 (sasrt-nx's, from vivapinata-nx) lets dynamic resolution step up when the next height has 1 ms of room,
  one step at a time, with a grid of heights per mode.
- Port 120 (from blur-nx) adds `audio_xma_kick_without_lock` (off): an XMA kick no longer waits for a decode in
  progress (Blur's console +5.9 % fps); the XMA frame cache can go up to 512 MB.
- Port 121 (sasrt-nx's batch CC2) gives the machine copies whole-program register liveness with the vector
  registers and forwards stack stores into vector loads (sasrt-nx: -2.5 % CPU). Check a game's convention with
  tools/cc_entry_census.py and cc_exit_census.py, and take it with a code generation.
- Port 122 (sasrt-nx's) makes tools/pgo_merge.py refuse a folder of streams from more than one build.
- Port 123 (from blur-nx) adds CG-13, all guest float code in one flush mode (`BLUR_FPCR_ONE_MODE`, OFF: not
  bit-exact for scalar denormals; Blur's console +4.6 % fps), and its census.
- Port 124 (from blur-nx) counts every promoted call target as address-taken in leaf_dead_stores.
- Port 125 (from blur-nx) turns the user clip slot off for pipelines that write no clip distance (Renut's host
  passes on deko3d; not Blur's black band, which is its race intro: port 154).
- Port 126 adds tools/switch_remote.py (sys-botbase and sys-ftpd-light, the port's own SD folder only, no delete)
  and the porting guide's appendices on the console and RenderDoc.
- Port 127 (from blur-nx) keeps the console's EDRAM tricks working when `msaa_level` lowers a target's samples
  (port 118's default of 1): the sample-grid resolve, the EDRAM inherit, alpha to coverage with the game's own
  alpha test, and the depth restore's candidates go by the console's sample count.
- Port 128 (from blur-nx) lets SMAA run on RGBA16F composite targets (Blur's float composite).
- Port 129 (sasrt-nx's finding) makes port 45's deferred depth decompress drop the bound targets' serial and mark
  its texture used, as the other decompresses do (a later bind of the same targets could be skipped).
- Port 130 (sasrt-nx's R2) keeps a resolve destination's depth words probe when a dynamic-resolution step makes
  it again, so words nothing reads stay unwritten.
- Port 131 (sasrt-nx's) adds two resolve diagnostics, off by default (`sasrt_gpu_diag_depth_words`,
  `sasrt_gpu_diag_resolve_split`), and times the exclusive pairs in the profile header.
- Port 132 adds `tools/ult_port_sync.py` (sasrt-nx's), which takes the base's later ports into a game's port
  (docs/building.md section 7), and sasrt-nx's notes on what base ports cost it.
- Port 133 turns CG-13 (`BLUR_FPCR_ONE_MODE`) on in the Switch build at the user's word, and adds
  `tools/cg13_census.ps1`, the PC check of each game, to the porting prompt.
- Port 134 (from blur-nx) is the XMA frame cache v2: pair-keyed with clock eviction, one frame of catch-up,
  and the codec opened only for a sound that needs it.
- Port 135 (from blur-nx) adds the paired audio pump (off), the speaker config and channel census keys, and the
  stereo frame gain.
- Port 136 (from blur-nx) adds the any-mode float loads' second pass (vector forms under CG-13), the fused
  known-single forms, prefetch rules for the copies and the hand natives' lighter card marks.
- Port 137 (from blur-nx) makes the texture-extent memo two ways a set and names the devices that draw.
- Port 138 (from blur-nx) narrows the Begin*Vertices captures to the constants their shaders read, keeps the
  deferred chain ordered across devices, and queues resolves and clears with only their own state.
- Port 139 (from blur-nx) takes handle lookups off the global lock, starts the timestamp timer only for a game
  that imports it, and adds the direct stereo path and finer XMA and profiler counters.
- Port 140 (from blur-nx) adds the near-exact switches (off) with their censuses, store cards by the copies'
  rule, and leaves out FPSCR writes that change nothing.
- Port 141 (from blur-nx) makes the guard take a NaN that differs only in its sign as the same.
- Port 142 removes `kernel_timestamp_timer_on_import` (port 139's M-38) at the user's word: the timestamp
  timer runs from start-up again in every game.
- Port 143 (from tw2de_nx) drops Xenia's 100 ms wait on saves and dialogs (with the event reset it needs) and
  throttles XMP polling; whole 64-bit arguments, the disc swap's event and the scatter read are off.
- Port 144 (from tw2de_nx) yields at the Xenon's spin hints and unpacks NORMSHORT2 with NEON; its exact FPU and
  VMX forms, the 360's estimate tables, exact_fp and the missing instructions are off by default.
- Port 145 (from tw2de_nx) redeems quiet vertex streams, keeps unused render targets, uploads only the written
  rows of dynamic textures, uses the GPU's 16-bit formats and presents from a helper thread.
- Port 146 (from tw2de_nx) releases mutants without their mutex when nobody waits and reads files in 4 MB
  pieces, host buffers directly.
- Port 147 (from tw2de_nx) adds the PowerPC instruction test NRO (Xenia's hardware-recorded tests) and the
  console's time zone (off).
- Port 148 (from blur-nx) takes Renut's recorded binds, its per-draw lookups and its record lock off the
  frame jobs' path, scans only the changed chunks for set words and adds the Renut audit's CPU batch
  (Blur's console: +3.5, +0.5 and +0.4 fps).
- Port 149 (from blur-nx) never leaves a sample-grid resolve in the view's image (the colour hand-over).
- Port 150 (from blur-nx) caches each indirect call site's target, loads doubles in the vector unit, drops the
  barriers of counted loops and gives the guest compare-and-swap and fences the PowerPC's orderings
  (acquire in a game with isync); the ABI-trust copies are off.
- Port 151 (from blur-nx) gives small C++ allocations per-thread free lists on the Switch (32 MB arena).
- Port 152 (from blur-nx) skips the APC lock on an empty queue and adds the startup-notification option,
  Sphaira's forwarder ids, the guard's keep list and the audio pump's frames (off).
- Port 153 (from blur-nx) lists the blocked guest waits in the stall watchdog's dumps and adds the profiler's
  interval, call-count switch and audout counters, and deko3d's crash breadcrumbs.
- Port 154 (from blur-nx) adds its census, signature, crash-report and RenderDoc tools, and corrects ports
  125 and 145.
- Port 155 (from blur-nx) scales a target's colour by its exponent bias as well as its alpha, and keeps a
  sample-grid resolve from being skipped as unchanged (Blur's menu backdrop). Take it with a shader package
  made again (tools/switch_shaders.ps1).
- Port 156 (from blur-nx) counts the game frames at Swap, so the captures' video works in a game that
  swaps without Present.
- Port 157 (from blur-nx) sends a GPU submission that nvservices refuses again in halves instead of
  aborting (Blur's map-load crashes, a Timeout on a full GPFIFO ring).
- Port 158 (from fnxf_xiii) builds the function registration file at -O0 in the Switch build (1,171 s of a full build down to 37 s).
- Port 159 (from fnxf_xiii) adds kernel and SDK fixes from fnxf_xiii, off by default (timer due times, profile settings, HOME close,
  PC keystrokes), and cleans SaltySD's page.
- Port 160 (from fnxf_xiii) makes the store cards evaluate their address once (less code, fewer loads).
- Port 161 (from fnxf_xiii) holds back barriers between buffer copies, runs the frame bookkeeping after the present, writes deko3d's
  log on its own thread and fixes the surface memo (the EDRAM base).
- Port 162 (from fnxf_xiii) speeds up uam's compiles and frees what each compile leaked.
- Port 163 (from fnxf_xiii) adds uam's register pressure passes, off by default (banjo_deko3d_uam_pressure).
- Port 164 (from fnxf_xiii) sends a frame to the GPU in pieces sized by the frame before, and takes scratch memory out of two host shaders.
- Port 165 (from fnxf_xiii) adds banjo_deko3d_swap_interval (1-4 refreshes an image).
- Port 166 (from fnxf_xiii) adds the MSAA sample mask and absolute wait timeouts, off by default.
- Port 167 (from fnxf_xiii) adds guest callers to the stall dumps, a GPU fault report and better gap tools (find_gaps.py,
  runtime_gap_resolver.py, code_pointer_scan.py).
- Port 168 (from fnxf_xiii) keeps a replaced texture a while for its content's return (no upload again).
- Port 169 (from fnxf_xiii) adds the scaler's source crop at present, off by default.
- Port 170 (from fnxf_xiii) lets a D3D fence wait for pending memexport results, off by default.
- Port 171 (from fnxf_xiii) untiles large texture levels on two helper threads with the render thread.
- Port 172 (from fnxf_xiii) lets the guest's vblanks follow the display's refreshes, off by default.
- Port 173 (from rehatched-nx) adds hook bodies for later XDKs (GetDeclaration, Bind and gamma with Flags), not bound.
- Port 174 (from rehatched-nx) can keep every bound surface's header as bound (banjo_renut_all_surface_headers, off).
- Port 175 (from rehatched-nx) translates a shader export to a register with no name as a plain register write.
- Port 176 (from rehatched-nx) lets input_script split at ';' and spaces, and adds the XDK 2.0.9407 notes.
- Port 177 (from blur-nx) adds Blur's Renut host batch (render thread ~16 % faster per draw on its console),
  1 % lows in the 10 s report, the image heap's spare chunk, the UI-upscale band fix and the game menu.
- Port 178 (from blur-nx) wires the game menu into the base's app (A+B+X+Y+L+R opens it, + closes it).
- Port 179 (from fnxf_xiii) adds the EDRAM carry, off by default (banjo_renut_edram_carry): a colour target drawn
  without a clear in a frame starts from the picture last written over its EDRAM base.
- Port 180 adds menu_background_opacity: the game menu's black background in percent, a row under Menu colour and
  Menu font.
- Port 181 turns port 168's texture park off by default: on Blur's console it drew whole races with ghosting,
  colour fringes and grain.
- Port 181 corrected (Blur, the same day): the texture park did not break Blur's picture (that was slow
  instrumented builds); it stays off because it took back no texture in Blur or Katamari.
- Port 182 (from blur-nx) sends the game menu's combo once a press across pads (Ryujinx with three pads opened
  and closed the menu at once).
- Port 183 (from blur-nx): with logging off, stderr stays in memory (a crash report carries it) and nothing is
  written in logs/; with logging on, rex_stderr.log appears at its first write.
- Port 184 (from blur-nx): the forms self-check expects what the near-exact switches choose (#1, #17).
- Port 185 (from blur-nx): tools/run_pc.ps1 -Game and tools/switch_remote.py mv (refuses to replace a file).
- Port 186 (sasrt-nx's sync): the post-codegen passes find the generated files by the port's project name
  (<project>_recomp.N.cpp, _pch.h, _init.cpp), not renut_ only; near_exact.py stopped and fp_env_files.py missed
  the FPSCR writers in a port with another name.
- Port 187 (sasrt-nx's sync): port 144's builders in rex::codegen::extra_insn, so a port's own build_ldbrx (and
  the rest) still links.
- Port 188 (sasrt-nx's sync): A/B targets 256-511 are a port's own; the base's stay 1-255.
- Port 189 (from sasrt-nx): the game menu leaves out a settings row whose key the build does not define (a port
  without Katamari's frame_cap needs no edit there).
- Port 190 (from sa2-nx): FFmpeg's nine configure-made files (config.h, avconfig.h, ffversion.h, six lists) are
  in the tree; FFmpeg's .gitignore had kept them out, so a fresh clone could not build.
- Port 191 (from S4ep1-nx, with culdcept-nx): tools/built_ptr_scan.py lists code addresses built in code that no
  translated function starts at (Sonic 4's Mad Gear crash); pointer_fixpoint.py reads ori's source right.
- Port 192 (from TFU-nx via S4ep1-nx): a semaphore's release wakes one blocked thread per count, not all.
- Port 193 (from TFU-nx via S4ep1-nx): a toml that does not parse is reported; logs and crash reports start with
  the build's stamp; the last launch's logs are kept; the guest crash report on the PC too.
- Port 194 (from TFU-nx via S4ep1-nx): build fixes, a shader the translator cannot take left out, the shader
  cache's blobs by #embed.
- Port 195 (from S4ep1-nx): input_stick_deadzone (off); the game's message boxes at twice the size.
- Port 196 (from TFU-nx and S4ep1-nx): Renut takes XDK 2.0.6534's and 2.0.11626's device snapshots, render
  heights from 360, the FPS overlay counts the images shown, GetFunction hook bodies (not bound).
- Port 197: tools\build_pc.bat runs code generation and post_codegen first on a fresh clone.
- Port 198 (from deadpool-nx): XMA freeze fixes (a frame split across packets, a decode loop that writes nothing,
  a disable during a worker's decode).
- Port 199 (from deadpool-nx): stack forwarding ends at every branch and call.
- Port 200 (from deadpool-nx): inline_memcalls.py takes several memcpy / memset addresses.
- Port 201 (from deadpool-nx): the guest spinlock helpers leave another thread's IRQL alone.
- Port 202: sasrt_renut_depth_restore off by default (it drew Sonic 4's title sky white); sasrt-nx sets it.
- Port 203 (from sims3-nx): saves on Horizon: delete on close, an open file replaced, one Horizon file per path.
- Port 204 (from sims3-nx): raw device paths canonical; a module's title-update patch from update:.
- Port 205 (from sims3-nx): a title's relaunch of itself loads the NRO again with its launch data.
- Port 206 (from sims3-nx): the L+R+trigger shortcuts fire on release, and not with both triggers.
- Port 207 (from culdcept-nx): Shader containers of version 0x10.
- Port 208 (from culdcept-nx): banjo_renderdoc_game_s ticks from the Swap hook.
- Port 209 (from culdcept-nx): RENUT_ALPHA_TEST_UNORM8.
- Port 210 (from culdcept-nx): headless_keyboard_text.
- Port 211 (from culdcept-nx): Renut's GPU callbacks.
- Port 212 (from culdcept-nx): thread_suspend_log.
- Port 213 (from culdcept-nx): The device's own vertex declaration.
- Port 214 (from culdcept-nx): banjo_renut_diag_fast_force.
- Port 215 (from culdcept-nx): A cancelled keyboard.
- Port 216 (from culdcept-nx): Switch.
- Port 217 (from culdcept-nx): XamInputGetState clears the state of a controller that is not connected, as the console does.
- Port 218 (from culdcept-nx): Read-only game files keep their host handle after the guest closes them.
- Port 218, its follow-up (from culdcept-nx): an open that fails while game-file handles are parked closes them all and is tried again.
- Port 219 (from culdcept-nx): With the indirect census on, an indirect call outside the image is logged with its guest function and call site, before the "unregistered function" stop that names only the target.
- Port 220 (from culdcept-nx): A controller that connects after the game showed its sign-in screen is signed in as a guest.
- Port 221 (from culdcept-nx): input_script_p2 / _p3 / _p4.
- Port 222 (from culdcept-nx): The draw log.
- Port 223 (from banjo-nx): port 87's tiles-once check reads this XDK's device offsets.
- Port 224 (from banjo-nx): post-codegen tools: indirect sites keyed by their own function, the r1 / lr proofs with the base's own helpers.
- Port 225 (from banjo-nx): run_pc.ps1 quotes paths with spaces; six diagnosis tools.
- Port 226 (from banjo-nx): the forms self-check knows REX_NX_FCTI_NO_NAN; banjo_hot_bulk_lines.
- Port 227 (from banjo-nx): a game may change its Settings rows in the game menu.
- Port 228 (from banjo-nx): deko3d unpacks a shader's GLSL when it needs it instead of keeping it (the console's out-of-memory crash after level loads).
- Port 229 (from banjo-nx): pipelines a draw asked for are built before the list's.
- Port 230 (from banjo-nx): the Switch writes rex_profile.log only with logging on.
- Port 231 (from banjo-nx): BANJO_GENERATED_NO_TRAPPING_MATH keeps -ftrapping-math on the files that set the rounding mode (the switch stays off).
- Port 232 (from banjo-nx): the DKSH cache tool's --round-guess; banjo_deko3d_log_misses.
- Port 233 (from banjo-nx): the stage census's off check costs a load, not a call.
- Port 234 (from banjo-nx): the shader compiler's share of its core counts every compile.
- Port 234, its follow-up (from banjo-nx): a draw's shader compile never waits behind the compile rest.
- Port 235 (from banjo-nx): profile_per_draw.py, ab_halves.py, deko3d_miss_coverage.py --nearest.
- Port 236 (from banjo-nx): the renderer's diagnostic censuses compiled out of the Switch build (BANJO_SWITCH_DIAG_CENSUS, off).
- Port 237 (from banjo-nx): the GPU round's On() is one byte load.
- Port 238 (from banjo-nx): one copy each of FillTextures, PushFloatConstants and Replay; train PGO again after ports 236-238.
- Port 239 (from banjo-nx): BANJO_SWITCH_RENUT_DEBUG_INFO (-g for the renderer and plume, the same code) and tools/profile_inline.py.
- Port 240 (from banjo-nx): the NaN flush key read once a constant upload, not once a group.
- Port 241 (from banjo-nx): an urgent shader compile (a fetch-specialised pipeline) takes no compile rest.
- Port 242 (from banjo-nx): -fno-threadsafe-statics on the switches' files the draw path calls (ultimate.cpp, banjo_renut_tuning.cpp, render_thread.cpp); AbTargets under std::call_once.
- Port 243 (from banjo-nx): the A/B word as a plain int for the draw path (g_ab_off_plain); Latch() tests a flag on its own line.
- Port 244 (from banjo-nx): the 10 s report's per-draw counts off with log_level "off" or banjo_renut_draw_counts = false (the A/B's draw count kept).
- Port 245 (from banjo-nx): the GPU round's On() answers as plain bytes.
- Port 246 (from banjo-nx): FillTextures' skips: an unasked call's compare and copy, a slot answer's epoch buckets (A/B 170).
- Port 247 (from banjo-nx): PrefetchShaderBehind skipped for a stage whose shader is the last op's (A/B 171).
- Port 248 (from banjo-nx): TextureFetch::FromGuest in NEON.
- Port 249 (from banjo-nx): banjo_renut_ring_spin_us, an experiment (0, off).
- Port 250 turns port 161's banjo_deko3d_copy_run_barriers off by default: on Blur's console it drew rainbow colour
  fringes in races, its release NRO too (the ghosting port 181 blamed on the texture park).
- Port 251 (from banjo-nx): the deko3d command stage on the system core (4-core mode; the render thread records, a
  thread on core 3 plays into deko3d), the cache-warming helper and render-thread cycles 1-4: in N&B on the console the
  render thread -14.9 % a draw, fps +6.4 %. Kick submits off and the SMAA hand-over on, on the Switch.
- Port 252: four cores for Katamari again (its forwarder 0100080021954000 in its tomls), so port 251's stage has core 3.
- Port 253 (from rr6-nx): tools/deko3d_variant_cache.py --generic also writes each pipeline's own generic variant
  (926, 950-973 and 977 stay in it), which the prebuild otherwise compiled blocking: RR6's 10 % GPU gap after the sync.
- Port 254: the uam compile thread on core 2 by default (banjo_system_core_uam off); port 251's stage and warm helper
  keep core 3, where a race compile took minutes under them.
- Port 255: dynamic resolution with a switch for each mode (handheld off, docked on at 972-1080 by default),
  the game menu's fixed and dynamic resolution rows for each.
- Port 256 (from sasrt-nx): sasrt_compile_threads_core (2): every shader compile thread on core 2 (-1 floating, -2 the
  old keys).
- Port 257 (from sasrt-nx): sasrt_resolve_remake_carry: a resolve destination remade at a dynamic resolution step keeps
  its content; sasrt_resolve_alias_previous, off.
- Port 258 (from sasrt-nx): weak stand-ins for the FPS overlay's counter and RenderDoc's game frame tick, so ports
  without those files build display_sync.cpp and frame_stats.cpp.
- Port 259 (from sasrt-nx, rr6-nx, culdcept-nx): the smaller game files in the SDK: .lz4b version 2 (ZXC), NAME.hevc
  (H.265 movies), NAME.opcm (PCM as Opus), NAME.xmo / NAME.xmop (XMA as Opus), the merged lookup, libopus (rexopus) and
  tools/switch/nxvideo as the static library renut_nxvideo.
- Port 260 (from sasrt-nx): its render-thread rounds 2-4's 13 universal items (A/B 190-203, groups 241-243), on.
- Port 261 (from sasrt-nx): sasrt_resolve_alias_previous (off) no longer takes a read of the latest depth resolve's
  words (stripes through SASRT's far scenery below 1x).
- Port 262 (from the Cave ports): the handheld GPU boost (RexSwitchApmApply) changes nothing when the clocks read 0
  (Ryujinx: the SDK overlays drawn after it stayed invisible).
- Port 263: sasrt_gpu_seed_cpu_direct off by default (banjo-nx's vertex explosions with it on).
- Port 264 (culdcept-nx's two-size VFS index, for every kind): the index keeps a stand-in's SD size, so a game
  folder with .lz4b / .hevc / .opcm / .xmo / .xmop files is no longer scanned again at every start.
- Port 265 (rr6-nx's): downloadable content read in place from its packages, no longer unpacked at the first start.
- Port 266: a VFS index made by the web installer is taken from a renamed folder and always validated, so the first
  start skips the full scan.
- Port 267 (Katamari): the movies by FFmpeg's WMV3 decoder, or by NVDEC once the installer re-encoded them to H.265.
- Port 268: predicated tiling: a draw predicated to one tile keeps its screen viewport (Katamari's collection
  screen, columns 2 and 4).
- Port 269 (the Peggle 2 session's finding): the app's dialogs are released in OnShutdown, before the SDK frees
  their drawer (a normal quit faulted in ~GameMenuDialog).
- Port 270 (sasrt-nx 1.0.1, blur-nx's): newlib's break moves under malloc's lock, and the GPU region's free bottom
  goes back before a move fails (in place: no malloc inside newlib's extend).
- Port 271 (sasrt-nx 1.0.1): the memory governor watches the CPU side's own room (heap and the region's free
  bottom), and the GPU region leaves the CPU side a reserve (sasrt_region_cpu_reserve_mb, 160).
- Port 272 (sasrt-nx 1.0.1): sasrt_dynamic_docked_start_top, off: docked dynamic resolution may start at its top.
- Port 273 (sasrt-nx 1.0.1): a bad_alloc crash reason gets the heap's figures.
- Port 274 (banjo-nx's): the DKSH cache's index file: the start reads the records from it instead of walking the cache.
- Port 275 (banjo-nx's): a draw repeated for the next predicated tile is drawn once over both tiles (tiles one above
  the other; pass twinsel for a listed shader whose twins differ in one register).
- Port 276 (banjo-nx's): a 60 cap never holds a frame past its time to rejoin the refresh grid.
- Port 277 (banjo-nx's): deko3d_variant_cache --runtime-log alone, switch_remote.py append. Its EndTiling
  resolve-once is not taken (the base's EndTiling is Katamari's form).
- Port 278 (vivapinata-nx's): an XMA sound at 22,050 Hz is taken from 24 kHz Opus.
- Port 279 (sa2-nx's): the colour and depth hand-over draw a target's other destinations before the last one takes
  its image (a target resolved into two textures lost one: SA2's shadows).
- Port 280 (vivapinata-nx's): port 275's tile-twin compare takes the device snapshot's end and m_Constants from d3d.h.
- Port 281 (banjo-nx's): a resolve left in the UI target's image is settled before the UI scale pass writes the
  target (N&B's front buffer lost one a frame).
- Port 282 (blur-nx's): a refused GPU pin or mapping is tried again for up to 10 s, and deko3d's aborts write
  rex_crash.log; the nv failure-injection and stress tests (off).
- Port 283 (blur-nx's): audout's refused buffers are appended again instead of lost.
- Port 284 (ilomilo-nx's): the host geometry shaders write no clip distance where the vertex shader writes none
  (Ryujinx clipped rectangle lists on an undefined value: wedges; the console was unaffected).
- Port 285 (ilomilo-nx's): the tile-twin merge's literal check reads the active shader table.
- Port 286 (ilomilo-nx's): Katamari's SetGammaRamp / SetPWLGamma take Flags; port 173's Flags hooks bound.
- Port 287 (ilomilo-nx's): the lock hooks' later-XDK forms with the unused second argument (not bound here).
- Port 288 (ilomilo-nx's): `ilomilo_physical_census`, live D3D physical allocations by size and caller (off).
- Port 289 (ilomilo-nx's): PA_CL_CLIP_CNTL's clip_disable and rectangle-list depth clamping, as keys (off).
- Port 290 (ilomilo-nx's): the Switch's player numbers (on), sign-in on connect and local profiles for players 2-4
  (off), a player's own gamer picture (ilomilo's two-player leak).
- Port 291 (ilomilo-nx's): its tools (hook bypass check, the Ryujinx rexglue logs, RenderDoc geometry-stage tools and
  more); the copy tool leaves out a bulk entry a source names.
- Ports 292-311 (asura-nx's, hardened: every behaviour change keyed): SDK safety fixes (UTF-8 never throws, bounded
  content names, XamContentCreate's root name), Switch input and paths, XMA inline mode 3, guest thread layout options,
  EDRAM 32bpp view sync and alias clears, the stacked resolve alias, spec words only for written targets, the fixed16
  bias clamp, hardware sRGB, null textures, depth dirty rectangles, BeginIndexedVertices, POSITION5-7 (opt-in),
  LOG/RSQ of |x|, newer fetch forms, deko3d vertex state, tools, sampler descriptors, hitch windows and the pacing
  panel. Picture changes are off by default.
- Ports 312-318 (deadpool-nx's, hardened): NtOpenFile's ShareAccess, the read position, the overlapped result last,
  ListFiles, the content manager's I/O, DLC keys, a frame diagnostic, a system-core duty cap, render-thread speed-ups
  (on, keyed), sparse streams and drop unused depth (off), small items.
- Hardening of ports 284-291 and two base gaps found by the audits: the fast path's render-state words include
  clip_disable (port 289's key) and its number keys on the targets' gamma and bias bits.
- Port 319 (deadpool-nx's, found by the audit): TryCustomOverride, a port's hand-written native ahead of a copy.
- Ports 320-328 (S4ep2-XBLA-nx 0.5.1's, hardened): diagnostics, 32_FLOAT view pairs and 7e3 resolves (off), the
  waterfall GLSL pass (opt-in), frame captures (off), shader variants prepared before the game (off), build order, merged
  vertex inputs (off), XDK tools.
- Ports 329-331 (blur-nx 1.0.2's save-crash fixes, GitHub issue #9, hardened): the XMA frame cache under the memory
  governor, atomic saves (a save written again set aside until the new one closes, put back after a crash mid-write), a
  bounce buffer that falls back instead of throwing, the APM hint without Mass Effect's key.
- Port 332 (blur-nx's): content_backup_root's copies one folder per profile.
- Port 333 (blur-nx's advice): content_backup_root copies saved games only, not DLC folders.
- Ports 334-357 (dmc_devil-nx v1.0.0's, hardened): static modules and their store cards, flags and title-update path,
  Katamari's pack hiding only in Katamari, UTF-8 NRO names, port 315's recorded index count fixed, device offsets in one
  place, exact hand-over and resolve savings (all-KEEP stencil, masked colour targets, one-target float resolves, blend
  words), shader tool speed-ups; picture changes off (wide alpha, vector kill lanes, sRGB RGBA8, write-order view sync,
  full-screen take, uam flags, the PWL fit, CRT cards after the write).
- Ports 358-369 (pokersmash-nx 1.0.0's, hardened): profile settings saved without a throw, under a lock, within the
  console's size; the main thread on processor 0 and a gamer picture from a Switch user's icon or a file (both off, a
  game's toml turns them on); a PC crash report's host stack scan (off); the hot copies' shard count in one line;
  diagnostics and tools.
- Port 370: tools/state_block_scan.py, whether a game uses Direct3D state blocks (Poker Smash: its two; Katamari: none).
- Port 371: per-XDK signature tables of Renut's hooks (XDK 2.0.5632 from Katamari, 2.0.6534 from Poker Smash), the `struct` mask and the `hooks` command of tools/xdk_sigmatch.py.
- Ports 372-384 (ssasr-nx's sync up to fe59765a, hardened and audited): the guest block hook and guest critical
  sections for title hooks, data on 2 MB blocks (off), threads by start address, the host50 batch (exact, on),
  the submit worker, setter log and draw runs (off), loads batches A/B (the ring kept at 16,384), urgent GPU
  rounds, depth slices (off) and cleared resolves, register passing in the copies, the non-exact switches and
  censuses (off), XenosRecomp's do-while loops, build and tool fixes.
- Port 385 (ssasr-nx's 7c0cd28b and bcf8edc0): the capture pool's churn (rounded growth, a 64 MB cap by default,
  ssasr_capture_pool_mb), the hooks' fast-path counters relaxed, SsFilter's anisotropy lookup only when needed.
- Port 386: the porting prompt's not-exact censuses (step 7) and media step (step 8); the loose barriers' keep list per port.
- Port 387: the data and bss on 2 MB blocks on by default (`ssasr_code_blocks_data`; `= false` in the player's toml
  keeps them on 4 KB pages; with no heap for the copy, the code alone); the rebasing prompt's not-exact censuses and
  media step.
- Port 388 (ssasr-nx's 941eac99, N18): named state tags can stand for a port's own chunk sets (`ssasr_tags_narrow`, off;
  `ssasr_tags_narrow_map`, empty), with a census for the candidates and a helper for the port's hooks. No gain on
  ssasr-nx's console; Beautiful Katamari's staged draws carry no state tag.
- Port 389: the porting and rebasing prompts take ssasr-nx's console results (the submit worker the one win, the setter
  log a loss, draw runs and N18 nothing) and a rule: less work on the PC is a candidate until the console's A/B.
- Port 390: asura-nx's clamped generic pipelines off by default (`asura_renut_generic_keeps_clamps`): a draw waited for
  their compile, stalling the render thread up to half a second in a Gears of War port.
- Port 391: a guard that checks the float constants are where d3d.h says (`renut_delta_layout_guard`, every 256th
  capture, retiring after 1024 clean looks; 0 turns it off): a game whose constants lie elsewhere gets an error line
  and the newer delta paths off instead of a grey picture. Both prompts check the device layout first.
- Port 392: the porting prompt's first census run also takes the relaxed-float, delta-chunk, call-verify, indirect-call
  and audio-channel censuses; step 7 decides from its numbers.
- Port 393: the rebasing prompt's first census run takes the other censuses too; the indirect call census a file a
  scene in both prompts.
- Port 394 (ssasr-nx's 1.0.0 commits): triangle lists past their vertex fetch range cut as the 360 leaves them (hardened
  to a dead suffix), small resolves the CPU reads written back to guest memory, a brightness option, a configure-time
  toml check; the post chain's ping-pong and N60/N61 off.
- Port 395 (Gears-NX): real occlusion queries (off, with a port's Issue hook), a faster start (the GPU profile on a
  thread, the pipeline list in one read, the XEX's crypto on the CPU's instructions), ReverseNX-RT's saved mode, the UI
  target kept, PC Vulkan uploads, threads placed by entry point, SDK hooks for ports.
- Port 396 (Fable 2 NX's SDK fixes): a null IO completion wait, reference leaks, TOML strings and saved keys in the
  settings file, DbgBreakPoint as on a retail console, a real crash instead of a hang, the Renut-off fallback's
  registers, the emulated GPU's ring, setjmp / longjmp in the dead-store pass; allocation failure lines.
- Port 397 (Fable 2 NX's renderer): upload-chunk guards against GPU faults, fewer export shader compiles, the
  _AS_16_16_16_16 twins, DXT3A sizes, more scratch, known-taken jumps off the state machine, the deko3d image pool,
  lock-driven textures checked at every bind.
- Port 398 (tekken6-nx): a codegen miscompile in loop_locals.py, SignalObjectAndWait's Alertable from the right
  register, the message box with the controller.
- Port 399 (sleeping-dogs-nx 1.0.3): a NaN-safe stereo fold, preferred cores, a thread-name race, the guest backtrace
  in crash reports, mismatched title updates rejected.
- Port 400 (sleeping-dogs-nx's kernel waits): its whole threading file as a build-time alternative (CMake
  REX_THREADING_HORIZON_WAITS, off); the address wait's signal stores ordered.
- Port 401 (sleeping-dogs-nx): handle lookups without the table's lock, in reader stripes (off), the writer's wait
  bounded.
- Port 402 (sleeping-dogs-nx): guest critical sections on Horizon's address wait (off); its spin-count cap left out.
- Port 403 (tekken6-nx): the fast mutant acquire, one compare-and-swap for a free or own mutant (off), with its test.
- Port 404 (tekken6-nx): PulseEvent and SignalObjectAndWait as the 360 does them, and strict grants on the address
  wait (off), with their test.
- Port 405: the census of ports 400-404 in the porting and rebasing prompts' census run (a threading census line,
  the Switch profiler's late releases); each key turned on for a game when its census is fine.
- Port 406 (Fable 2 NX): a vertex fetch at a small negative index reads the guest memory before its buffer, as the
  console does (its particle trails' "laser beams").
- Port 407 (Fable 2 NX): a tiled texture a CPU lock wrote is hashed whole at its next check (a video frame the
  sampled hash missed).
- Port 408 (Fable 2 NX): a memory export writes back only the words the GPU changed from its seed (CPU writes in the
  range kept: its heap corruption).
- Port 409 (itc-nx): XenosRecomp splices a loop's outlined cold branch back in, so such shaders leave the switch(pc)
  state machine (Import Tuner Challenge: 198 pixel shaders, 0-2 fps scenes on the console fixed).
- Port 410 (itc-nx): the rectangle list geometry shader's position parameter; the shader dump takes XDK 2.0.3215's
  containers.
- Port 411 (itc-nx): the renderer's latched switches and hot draw helpers inline; two build fixes for its options.
- Port 412 (tekken6-nx): post_codegen takes the executable the manifest names (ro_constants kept the import records'
  loads as loads for a game folder outside the repository).
- Port 413 (tekken6-nx): D3D12 pipelines take their stencil reference (every stencil draw on the PC used 0).
- Port 414: guest memory queries one page past a heap's end no longer read past the page table.
- Port 415 (Fable 2 NX): vertex declarations show the guest the original object's count and elements.
- Ports 416-419, the shader round (exact or closer to the 360, on by default; the user, 2026-11-30): gears-nx's float
  literals (no fp64 in the gamma fetches; bit-identical), sleeping-dogs-nx's Xenos LOD rules (computed plus register LOD
  plus bias) and two-component swizzle (RGGG), and nine fetch-type slots for banjo_gpu_fetch_spec (pipeline list
  version 8). Katamari's shaders are unchanged by them.
- Port 420 (Theft4-NX): the XAudio mix native takes vmaddfp as the generated code does (fused on the Switch).
- Port 421 (Theft4-NX): a refused allocation in the XMA frame cache leaves the frame uncached instead of ending the game.
- Port 422 (Theft4-NX): the spin-lock exports' raw bodies take the caller's PCR directly (no context check a call).
- Port 423 (Theft4-NX): an SDK shortcut inside input_menu_combo no longer fires with the game menu.
- Port 424 (Theft4-NX): an app hook as each guest thread starts (RexAppGuestThreadStarting; empty by default).
- Port 425 (Theft4-NX): the stack-forward and call-reload checks log each mismatching site once.
- Port 426 (Theft4-NX): Zcull is dropped after the EDRAM depth restore (deko3d), through the command stage.
- Port 427 (Theft4-NX): D3D12's command fence waits by value (a fence signalled twice could hang the PC's present).
- Port 428 (Theft4-NX): the depth restore's half-tile swap in guest pixels, at any render scale.
- Port 429 (Theft4-NX): the render-state number's hash covers sig[7]; a new RB_COLOR_INFO raises the surface epoch.
- Port 430 (Theft4-NX): the debug overlay's frame statistics are fed.
- Port 431 (Theft4-NX): the renderer's host threads are named on the Switch (the CPU profiler, the named thread tables).
- Port 432 (Theft4-NX): the 10 s report's draw counts are kept only where its lines are logged.
- Port 433 (Theft4-NX): the deko3d barrier options are logged at start.
- Port 434 (Theft4-NX): banjo_renut_fast_draw_verify says where the keys differ.
- Port 435 (Theft4-NX): SetFence's two device offsets are named in d3d_native.h.
- Port 436 (Theft4-NX): the overlay counts its presents; the game menu logs that it is drawn and presented.
- Port 437 (Theft4-NX): the draw log shows the stencil words and the pipeline key's hash.
- Port 438 (Theft4-NX): the copies' lvlx / lvrx / vor triples as one 16-byte load (THEFT4_HOT_MERGED_LOADS ON).
- Port 439 (Theft4-NX): the guard makes a prefix difference again before counting it.
- Port 440 (Theft4-NX): renut_stage_core3_fallback puts the command stage on core 3 without a system core (off).
- Port 441 (Theft4-NX): the record heap, ring sink and vertices scratch sizes are keys (the base's sizes by default).
- Port 442 (Theft4-NX): renut_restore_stencil restores the stencil with the EDRAM depth (off: eight passes a restore).
- Port 443 (Theft4-NX): banjo_renut_diag_show_texture takes a list shown in turn.
- Port 444 (Theft4-NX): renut_diag_ps_constants logs one pixel shader's constants and texture slots.
- Port 445: a draw whose nine-slot pipeline builds takes its four-slot one when built (port 419's cost).
- Port 446: port 408's export snapshot made once, its write-back by runs (the same words).
- Port 447: port 407's lock check no longer uploads a texture whose bytes are unchanged (two uploads a lock before).
- Port 448: port 394's verdict kept while the store cards prove the index list unwritten.
- Port 449: port 429's epoch raised only for format or exponent bias changes, and counted.
- Port 450: port 419's kept spec answers compare bound fetches 4-8 too (a draw could keep stale fetch types).
- Port 451: port 397's image pool reuses and trims with nothing else retired; no lock while none is ready.
- Port 452: port 397's lock-free records registered and dropped without the map's lock.
- Port 453: port 397's upload-ring guard cleaned once, not every frame.
- Port 454: port 394's clear-colour tokens made only with ssasr_handover_pingpong.
- Port 455: hot-path keys of ports 422 and 441 latched without a guarded static; port 395's thread line limited.
- Port 456: port 401's costs while off removed; port 403's thread key without a TLS guard.
- Port 457: port 399's NaN-safe stereo folds four samples at a time on NEON (bit-identical).
- Port 458: memo key fixes from an audit (a re-pointed surface header, held fetch slots, fetch filters, a kept smaller
  depth, options changed at run time, plume's bound state hash).
- Port 459: 44 hot-path keys latched without a thread-safe-static guard; critical-section settings in one word; the
  unlock scan only for textures; perf counter adds off when no report is written.
- Port 460: the porting and rebasing prompts check what ports 413-459 added (the merged loads' check run, the new
  count lines, the stencil restore and stage fallback decisions).
- Port 461: ssasr-nx's shader-cost batch 1 (A/B 306-316, on): fetch constants 8-15's conversion words, every fetch's
  resolution scale code, the texel step's size round trip where the scale is 1, the pixel origin (0, 0), and a vertex
  shader's bound fetches (index, layout, byte order, types 4-15, the host index offset 0) as constants of the draw;
  port 419's fetch types 4-8 and ssasr-nx's 4-15 in one key field; pipeline list version 9; the shader census tools.
- Port 462: ssasr-nx's shader-cost batch 2: a colour resolve copies only what changed since the same resolve
  (ssasr_resolve_dirty_rect, A/B 317, on); the frame's last resolve into a shorter front buffer is scanned out from the
  target's rows (ssasr_scanout_rows_handover, A/B 318, on); the UI depth target filled in parts (ssasr_ui_depth_partial,
  A/B 319, off); diagnostics (off) and the GPU profile by A/B half.
- Port 463: XMASetLoopData reads the caller's 12-byte loop data, not a whole context (rr6-nx; its looping music got a
  loop count of 0); only the loop fields written, one atomic word at a time.
- Port 464: the code generator's vpkd3d128 types 3-5 with the destination the source register read a copy (a negative
  first element came out positive; Beautiful Katamari has four such sites).
- Port 465: a clear with a depth target smaller than its colour target made one target at a time (Vulkan lost the
  device).
- Port 466: the colour hand-over and the drawn resolves hardened, keys on (Sonic 4 Episode II's pause garbage): a
  target that loses a left-in-the-image resolve has its later ones drawn (renut_handover_quarantine), a new
  destination's first resolve is drawn (renut_handover_seed_dest), a resolve's rect cut to the source's image.
- Port 467: upstream ReXGlue v0.12's srad / sraw carry for full shifts and fctid / fctidz at 2^63 (codegen options
  shift_carry_exact, fctid_2p63_exact, on).
- Port 468: a stub warns once per site; DbgPrint skips the guest format when its line would not be logged.
- Port 469: guest calls in tail position as guaranteed tail calls (tools/tail_calls.py, the last post-codegen step).
- Port 470: tools/swap_sink_census.py, an analysis-only census of whole-function swap sinking (0.2 % of loads in
  Beautiful Katamari and Ridge Racer 6 beyond what the compiler folds within a block; the pass not built).
- Port 471: the code generator's mtmsrd regions per thread (the process-wide mutex with -DREX_MSR_GLOBAL_LOCK).
- Port 472: audio_client_workers (on): an Audio Worker per audio render client, their guest code still one at a
  time.
- Port 473: renut_dksh_unlocked_reads (on): DKSH cache records read without the cache's lock.
- Port 474: heap_used_bitmap (on): range allocations search a bit per page (the same pages as the scan).
- Port 475: Renut's translator emits acyclic control flow with jumps back as straight-line code, not the switch(pc)
  state machine (RENUT_RECOMP_ACYCLIC_REORDER=0: as before); a census line per state machine shader.
- Port 476: renut_static_linear_textures (on, builds without store cards only): steady linear textures checked by
  their samples, their whole hash every 16th frame.
- Port 477: me_constants_exact_extent (on): the native renderer's float constants up to the last declared
  register when nothing reads one relatively.
- Port 478: ssasr-nx's Sunshine Tour shader items (A/B 330-336: layer counts, -FLT_MAX, texel step sizes and the
  GPU's reciprocals, the preshader), exact, on; their check and census diagnostics off.
- Port 479: ssasr_present_uncompressed (on): swapchain images without hardware compression; the compute scan-out
  (off) and plume's storage images on deko3d.
- Port 480: banjo_renut_smaa_also_after_ps, deko3d_variant_cache.py --code-copy, switch_remote.py rm, console_drive.py
  --tap; ssasr_cascade_layers came along, off.
- Port 481: sleeping-dogs-nx v1.0.4's split exports: an export's vector operands take the lanes the scalar half
  leaves (SD_RECOMP_EXPORT_SPLIT_LANES=0: as before); a census line per changed export.
- Port 482: sd_renut_scale_ratio_keys (on): the sampler and viewport caches keyed on a scale code's ratio
  (dynamic resolution's flickering textures).
- Port 483: port 400's optional threading file without the unlocked Event::Signal / Reset returns.
- Ports 484-504: pgr3-nx's hand-off (Project Gotham Racing 3): FPSCR on host threads, XDK 2099 tools, title
  playlists (WMA v2, MP3, Opus stand-ins), real occlusion answers (off), relaunched titles (off), frame_cap "Game"
  (the new default), uam's register allocator fix, the translator's cube directions in registers and unguarded
  reordered blocks, page hashes for cached ranges, async overlapped reads (off), bound fetch byte order, cube-face
  resolves drawn, analysis tools; hardened (keys, guards, a verify key, tests).
- Ports 505-508: dmc_devil-nx v1.0.1: STFS chains end at a missing hash entry; dmc_upload_ring_reclaim (on): GPU
  memory reclaimed and smaller upload chunks when one cannot be made; gears_fused_fp10_resolve (off, near-exact);
  tools/dmc_ue3_shader_scan.cpp.
- Port 509: ssasr-nx's shader variant predictor (tools/deko3d_variant_predict.py, --predicted, --shipped-only,
  --res-copies; tools/predict_curve.py, tools/res_check.py). Guide: docs/shader-variant-predictor.md.
- Port 510: the compressed (version 2) DKSH cache: the NRO unpacks dictionary-compressed records;
  tools/deko3d_dksh_dict.py, deko3d_variant_cache.py --dksh-dict.
- Port 511: tools/run_pc_verify.ps1 keeps its own keys apart from -Extra (they were the same variable).
- Port 512: frame_cap "Game" reads the presentation interval in D3D_InitializePresentationParameters as well (a
  game with its own device init); docs: a port's own texture size buffer words from entry 96.
- Port 513: `sasrt_export_cpu_wins` (off): a memory export's late write-back is dropped when the CPU changed its
  window since the seed (SASRT's frames-ahead-1 crash).
- Port 514: `sasrt_renut_kick_stream_copies` (off, exact but costly): with frames ahead, the game thread copies the
  dynamic vertex streams at each kick, and the render thread converts from the copies (no exploding meshes).
- Port 515: stream cache memory (on, the same pixels): overlapping whole copies refused, eviction for room at the
  cap, no over-cap whole copies while memory is low, the drain drops drawn, whole and fetch copies too.
- Port 516: a swapchain image without a memory block skips the present instead of crashing.
- Port 517: diagnostics: physical-heap read faults logged with the guest context, provisional pipeline binds,
  `sasrt_diag_fence_callers`.
- Port 518: tools: pass_nofxaa matches FXAA by shape again; gpu_profile_summary.py item names.
- Port 519: SMAA's edge pass with four samples a pixel (`sasrt_gpu_smaa_quad_edges`, on, the same pixels;
  SASRT's edge pass 0.95 to 0.82 ms a frame). Warning: `ddy` / `fwidth` read 0 in host shaders on deko3d (uam).
- Port 520: port 515's overlap share rule only while the stream cache evicts for room
  (`sasrt_whole_overlap_pressure_frames`; Ocean View back to 25 fps); the overlap memo before the page scan; kick
  notes without repeats.
- Port 521: uam keeps both powers of two when it folds a chain of multiplies (lp3-nx's uam patch 9; shaders that
  lost a factor now match their GLSL). The DKSH cache tag is `uam110-sw8-bnx5`: caches are compiled again, and the
  web installer needs its wasm uam and tag updated.
- Port 522: XNetRandom and XeCryptRandom give random bytes (`lp3_guest_random`; UE3 checkpoints kept actors by GUID).
- Port 523: a listener asked for an id it lacks stops being signalled (`lp3_notify_unmatched_reset`; Wwise spun).
- Port 524: the game menu blocks the controllers only while it is drawn (`lp3_menu_input_block_ms`, 500).
- Port 525: DKSH cache records written without the lookups' lock, synced once a second (`lp3_dksh_store_unlocked`).
- Port 526: the XDK's SwitchToFiber as host fibers for a game whose fibers the SDK's rexcrt hooks cannot take
  (`RENUT_GUEST_FIBER_SWITCH_HOOK`, `guest_fibers_host`, off; from lp3-nx).
- Ports 527-530 (from mw3-nx v1.0.1): stderr's kept bytes under a lock of their own; a host session's XSESSION_INFO
  and nonce filled, XSessionLeave and XNetCreateKey (`mw3_xgi_session_info`); single-level CPU 3D textures
  hashed whole (`mw3_texture_3d_whole_hash`); tiled levels untiled and swapped in one pass (`mw3_untile_fused`).
- Port 531: a guest thread without a processor mask can report its creator's hardware thread, as the XDK says the console
  keeps it (`mw3_thread_cpu_inherit`, off; from mw3-nx).
- Port 532: port 478's preshader off by default (`ssasr_gpu_preshader`, `ssasr_gpu_preshader_rcp`): they move GPU work
  onto the render thread (PGR3's console: +1.5 ms and +0.51 ms a frame); the 32 MB reciprocal model only with the second on.
- Ports 533-535 (from wwe2k14-nx): the read caches key files by their absolute path (`io_cache_id_absolute`); a stale
  stashed kernel handle replaced and a critical section's stash cleared at its initialisation (`kernel_stale_stash_check`);
  uam patch 10 (an inverted zero test of a SET_AND / SET_OR no longer folded), DKSH cache tag bnx6.
- Port 536: the kick copies (`sasrt_renut_kick_stream_copies`, off) also cover the vertex fetch data (bone palettes,
  instance data) and replayed recordings (`sasrt_renut_kick_fetch_notes`, `sasrt_renut_kick_recording_notes`, on; from sasrt-nx).
- Port 537: the DKSH cache sync thread is no longer detached (libnx has no thread detach: the game closed at its first
  stored run-time compile); tools/nvir_equiv.py, shader_equiv.py, renut_ab_pairs.py, deko3d_variant_cache.py --drop (from pgr3-nx).
- Port 538: pgr3-nx's exact GLSL passes in the default (nan7e3, selarm, switchif, dowhile2, vfetchbound); selconst and
  negabs out of it, tools/glsl_pass_exclude.txt for per-shader exclusions.
- Port 539: pgr3-nx's three exact uam passes (select arms, constant selects, early discards), on, each with a key.
- Port 540: MSAA and SMAA per mode (`msaa_level_handheld` / `_docked`, `banjo_renut_smaa_handheld` / `_docked`; the base
  menu's rows split), the right stick as the accelerator (`input_right_stick_throttle`, off; from pgr3-nx).
- Ports 541-544 (from wwe2k14-nx): volatile streams hashed at every 16th conversion and tiny colour resolves copied;
  DLC packages' tree from an index on disk and an audio gap counter; float depth as 24-bit unorm, the rumble
  shaper and a widened physical allocation (all off); type-0 fetch constants by base page (off, with a census).
- Port 545: `ssasr_gpu_fetch_scale_spec` and `ssasr_gpu_texel_step_size` off by default (PGR3's console: slower on the
  render thread and the GPU on the grid, no gain in a race).
- Ports 546-549 (from fnxf_xiii-2): untransformed one-tile draws in screen coordinates; a DLL asked for under another
  path is the loaded one; save folders listed in one directory read on the Switch; file reads wait for memexports
  over their buffer (off).
- Port 550: a depth target's stencil taken from the colour drawn over its EDRAM (`renut_edram_stencil`, from fnxf_xiii-2);
  port 395's real occlusion queries keep the renderer's own draws out of an open query.
- Ports 551-552 (from vivapinata-nx): uam takes 32 vertex inputs (was 16; the same DKSH for every shader that compiled
  before); `input_single_player` (off) makes every controller player 1.
- Port 553: the game's achievements written to achievements/names.toml beside the unlock file (`achievements_names_file`, on),
  for PortZone (GitHub issue 2).
- Ports 554-561 (from watchdogs-nx and me2a-nx): ranged allocations stay below their limit; the code generator's scans
  indexed (the same code, 2.7x faster on Katamari); the XMA key's CRC through ACLE; a command buffer's first op
  copies its shadow; deko3d clears new targets, its warp scratch and an optional GLSL size limit as keys;
  default.xex found through the file system; L+R+D-pad menus can be turned off; zxcb_pack checked and --lz4.
- Ports 562-568 (from fnv-nx): a bare relative path opens from game:\ as on the 360; a fence wait no longer sleeps
  through a completion that came between its check and its wait; deko3d compiles a shader once when two jobs ask for it
  at the same time; a game_data_root or update_data_root in the config file is used; d:\ opens as the disc's volume;
  uam's dual-issue pass can be skipped on Maxwell (off); quieter AllocFixed and XamContentResolve lines, and the
  package extractor reads raw dictionaries.
- Port 569: a texture with the integer number format reads its stored integers exactly (255, not 256), in every
  dimension (`renut_texture_int_exact`, on), with no cost to the fetches that have none (92 of Katamari's 94 shaders with
  fetch conversions compile to the same code). Every port remakes its shader package and DKSH cache once.
- Ports 570-574 (from pgr4-nx's render-thread round, measured on the console there: about -6.5 % a draw and ~2 ms a
  frame of waits): fetch copies inside one queued this kick reused, constants pushed without the compare while it rarely
  pays, latched switches, a relaxed ring test, the state lock held across published draws, two-way mesh objects, stream
  sources memoised, eager kicks ended and submitted by the command stage (with the present's wait for them), SMAA's
  blend framebuffers kept per target.
- Ports 575-578 (pgr4-nx's general fixes): XamEnumerate's count no longer uninitialised (a DLC-check crash), POSITION5-6
  and a TANGENT1 interpolator as port switches (off), XMA frames released at once with a big enough packet buffer, a
  movie file's id kept across opens, an "update" folder as the title update's root, and nxvideo's NVDEC driver kept.
- Ports 579-584 (upstream ReXGlue SDK v0.13.0, audited and hardened): a read/write lock's writer woken when the owner
  leaves (it waited forever), NtRemoveIoCompletion's 64-bit timeout, NtCancelTimer's one-byte state (3 bytes past it
  before), suspend and release counts as the console keeps them, wait-all duplicates refused, the memory queries and
  64 KB placement as on the console, file attributes ignored on set, three offline XAM answers, the FP mode forgotten
  after a mid-function hook, and a title update's header delta applied whole with every delta entry bounds-checked.
  Each under a key, on.
- Ports 585-589 (ds2-nx): shifted 16-bit jump tables read right by the code generator (on; Katamari's code unchanged),
  a switch bound from straight-line value numbering (off: it changes a regenerated game's switches), a primitives wait
  before a depth target read by a resolve is written again (deko3d, on: a shadow atlas's cleared rows), a new handle's
  slot found from a hint instead of a walk over every live handle, and a closed handle's object released after the
  kernel's global critical region. Each under a key.
- Port 590 (upstream ReXGlue v0.13.0): the transcendental shader results (exp2, log2, reciprocal, reciprocal square
  root, square root) rounded to fewer mantissa bits as the Xenos is thought to give them, as a translator switch
  (RENUT_TRANSCENDENTAL_BITS=21), off: the Xenos' precision is not known, and on it remakes a port's shaders.
- Ports 591-597 (Theft4-NX, U35-U45, audited and hardened): a shader compile borrows the waiting thread's priority only
  when that thread draws (Theft4's 1-8 s freezes), the stall dumps name a waited critical section's owner, dynamic
  resolution counts only GPU frames with a new game frame and keeps its heights' targets (a CPU-side choice as a key),
  a list of device chunks the marked deltas always compare, the EDRAM depth restore left out before a clear that
  overwrites all of it, the shader converter no longer binds a fixed texture through a temporary written again, and
  libopus optional on the Switch for a port without Opus media. Each under a key; the marked-delta list empty.
- Ports 594, 598, 599 (BigTheftNX-4): the marked deltas may learn unmarked chunks (off), a 4x view over a
  post-processing buffer at that buffer's 1x so its sample-grid alias is found at any render scale (GTA IV's white-out
  below 720 lines), and a full bindless table releases only its oldest idle textures down to five eighths. On.
- Port 600: ssasr_oob_triangles off by default (two guest-memory reads an indexed draw, ~3.3 % of GTA IV's render
  thread, no cut there or in Katamari); ssasr-nx turns it on in its toml.
- Ports 601-610 (kanelynch-nx, audited and hardened): the marked device compare survives the XDK's SetFVF (and the own
  declaration's address is one constant), the code generator's vsplt* read only their element bits, a longjmp hook for
  ports whose games switch stacks, read-only guest memory kept writable on request (off) with its census, System Link
  on offline sockets (overlapped receives and sends, getsockname, WSAWaitForMultipleEvents as Winsock has it), key
  events from any controller, the .opcm resampler twice as fast with the same samples and 4-8 channel streams, a
  split screen's clears kept to their viewport, and the translator's extra input sets as port switches (off).
- Port 611 (pgr4-nx's finding) adds a census of the features that cost every draw and act on few games: a 10 s line
  with what renut_edram_stencil and sasrt_gpu_skip_cull_both did since the start, zeros included, and
  tools/acted_census.py, which reads every log of a game and says which never acted. The porting and rebasing prompts
  turn those off in the game's toml (in ~140 of PGR4's console logs neither acted; off, they gave back ~1.4 % and
  ~0.4 % of its render thread). Both stay on in the base.
- Ports 612-623 (f3-nx, Fallout 3, audited and hardened): shaders multiply as the Xenos does (0 times anything is 0,
  infinity and NaN too), on the Switch by the GPU's own FMZ mode at no cost (uam patch 14: the GLSL package as before,
  the DKSH cache tag bnx7; F3NX's selects grew the package 8.2 % and the GPU code 6.4 %), an XMA loop's exit made by
  the game during a decode kept, a depth resolve read in another format through its own address given its own texture
  instead of guest memory, KeTlsGetValue straight from guest memory, the free-page search past whole runs of used
  pages, three dynamic-resolution settings (defaults as before), save thumbnails read back from the GPU at the game's
  lock (off; its note table's duplicate notes and weak hash fixed), FNV-NX's draws per command list (0: off), a 512 KB
  read-ahead for Bink movies, L+R+ZL and a ZL+ZR+Right achievements combination as player-build keys, a port's hook to
  convert another build's XEX at load, and hot copies of functions with tail calls.
- Ports 624-637 (nier-nx, NieR, audited and hardened): vertex declarations a game builds in its own memory read from
  there (the draws were dropped), every dropped draw counted, small resolves read back to guest memory at any level
  (an exposure's luminance pyramid), resolves into a level above 0 no longer written over level 0 and, with host mips
  off, written into their own level, a port's hook for the XDK's GpuLoadShaderConstantF4Pointer, the app's filters of
  file reads and controller state, achievement ID 0, the SaltyNX overlay's "inf", the SDK translator's LOD variable,
  the vertex kill pass by stage, the early-alpha tool's refused call and port 612's macros there, and the tools off
  Windows.
- Port 638 (the audit of ports 366-637): a crash with the command stage on when the EDRAM stencil (port 550) dropped
  Zcull outside the recorder, that feature's per-draw hash map made an array, a switch read at every handle made read
  once, version 2 DKSH cache records unpacked by the unlocked reads (they were read twice and unpacked under the
  cache's lock), and a test that expected an old setting.
- Ports 639-656 (pgr4-nx's second render-thread round, every change exact and measured on the console by in-run A/B,
  audited and hardened): the whole-buffer bookkeeping of dynamic data, changed fields by word (NEON compares), the
  pushed float constants by groups, one-pass half swaps, the present's CPU acquire, narrower spec answers, texture
  fills by slot and a 4-way texture memo, fetch sections skipped when nothing changed, five small keeps under one key,
  fetch cache families and contained copies first, tracked resolves skipped once covered, ring draw runs, mesh objects
  proven by their own interval, kept targets unhanded, the deferred chain's full chunk check (the chain stays off),
  the draw path's switches from one 128-byte table, and the store-card groups (the Switch only, guarded by the build,
  a compare-and-swap gap fixed); the measured-slower items off.
- Port 657: the porting and rebasing prompts remind the user to ask for PGO + LTO before a release build goes on
  GitHub, and wait for the answer.
- Ports 658-662 (pgr4-nx's third render-thread round, every change exact, measured on the console by in-run A/B,
  audited and hardened): the inlining pass (hot table switches with their fills out of line, the draw path's small
  helpers inline again, the record stream's cursor inline, the census scope empty when off), the switch table's
  later batches, the spec keeps, the texture memo's match-first and second lines, the page serials' 256-page newest,
  a delta chunk's one field from a table, the GPU profile's kept targets, the give-back list on its own line; one key
  for the seven keeps that came without one (renut_draw_round3_keeps); the measured-slower items off; pgr4-nx's own
  compare-and-swap card fix not taken (the base's port 655 already fixes it, for the Switch only).
- Ports 663-669 (game-code batch 1: 100 small universal ideas for the game code, docs/game-code-ideas.md; every one
  exact, keyed and tested, checked by the PC verify and poison runs): the whole-program liveness gains the CR fields,
  CTR and XER's carry bit, a checked indirect-call assumption for every volatile register and precise imports, hooks
  and traps; the machine copies take more callees (indirect calls, imports, pure hooks, MMIO, calls back into the
  root, busy members inlined) and hand over, reload and write back only what can differ from the context and is read;
  store-card runs reach across members, generated functions and the imports that cannot synchronise; promotions,
  layout and the copy lists come from the PGO run and PC censuses. Each function a copy header emits is held to
  24,000 inlined lines (2026-12-11: nested members inlined at every call site had made one copy 176,492 lines and
  the Switch build hours long; `RENUT_LOCALIZE_INLINED_CAP`). On the console (2026-12-11, against the NRO before
  the batch, ports 670-708 in): frame rate +1.3 %, the main thread -1 to +1 % a frame in the demos, but the
  thread that runs the game's draw and job work +12 %: no net gain yet (docs/game-code-ideas.md).
- Ports 670-689 (blacklight_reswitch, internally prototype-nx, read at 30548e2e; its changes to the base at port 390/391,
  each behind a key, audited and hardened; provisional numbers): a plain dcbz clears the whole 128-byte line (with
  tools/dcbz128.py for code generated before), an opt-in context copy across setjmp / longjmp (redundant here, off), simde_mm_vslo / vsro as
  one table lookup on AArch64, zero-timeout waits that keep the open draw run, a bounded spin before a condition's
  mutex, a prefetch of the dirty float constant groups, the stall watchdog's critical-section and last-release notes
  (and a census of blocking waits, off), a retry and a libnx fallback when a helper thread cannot be made, optional
  early physical blocks, boot marks on the card (off), a cached build timestamp, post_codegen step times, an NEON
  vpkd3d128 type-2 pack for the copies (tools/pack2101010_neon.py), the `b target` thunks codegen missed
  (tools/branch_thunks.py), a `replaced` option for localized.txt, a deko3d fence stall log. Off: the submit worker's
  spin, the display sync's multi-refresh no-late-snap, `precise` vertex positions, early physical blocks, boot marks,
  the wait census, uam's rectangle-list clip define. Not taken: LSFG frame generation, the game-specific D3D hooks and
  device offsets, its defaults flips, merge_split_stores.py (see PEER_PORT_REPORT.md).
- Ports 690-703 (Street12-NX v0.91.0's Source.zip, GPL-3.0, a rebase of FIFA Street on base b724b9f66: its general work,
  taken as a peer round, every behaviour change on a key, the ones not exact or that could change another game's picture
  off): a game's dispatch tables moved when they would run into another module's image (690), a game's other modules linked
  into the NRO (691), every exact post-codegen step on a module's own image (692), a game file served from another host
  file (693), controller pairing by console mode (694, off), the taps between two reads latched (695, off), the contained
  fetch copies' phase key (696), the 30 fps present cadence (697, off), the frame limiter's spin hint (698, off), render
  target blocks made ahead from the last peak (699, off), the game menu's shared fonts key (700), the PGO dump thread as a
  libnx thread (701), the texture replacement's placement fixes (702), a failed hand-over draw-out kept pending (703, off).
  Its suffix reuse of fetch copies, record heap cap, uam patches, DKSH cache items and many kernel / audio / heap items are
  the base's already (ports 474, 521-525, 535, 570, 558...); its Direct3D layout for XDK 2.0.20764, hooks, glyph and prompt
  system, locale, legal notice, tomls and installer are FIFA Street's own (see PEER_PORT_REPORT.md).
- Ports 704-708 (pgr4-nx's fourth render-thread round, commits cfa5e566..cef59639, every change exact, measured on
  the console by the balanced in-run A/B; PGR4's line bench 28.05 to ~25 ms busy a frame): the render thread's hot
  code pinned in the A57's instruction cache (RENUT_PIN_HOT_CODE, OFF for now at the user's word;
  tools/switch/renut_switch.ld planned by tools/switch/pin_plan.py, slots with a quarter's room, re-sized from a
  game's own build before it is turned on); the A/B's set-index and order biases taken out (renut_ab_balance); the per-draw commands inline,
  the zero stream once a list, bigger texture memo and mesh object tables, the bound state reset in place, captures
  given back 128 at a time, the give-back read-only (520) now on, the fast path's early prefetches left to
  FillTextures; the inlining pass, part 2; 569, 575, 580 and 584 off (measured slower).
- Port 709 (game-code batch 1's console fix): batch 1 made the thread that runs Beautiful Katamari's draw and job
  work 12-13 % slower a frame; its closure growth (ideas 98, 142, 127) is off by default and idea 70's card mark
  inline again (CMake RENUT_CARD_MARK_OUTLINE, OFF). On the console that thread then took 14-18 % less a frame than
  with them, the main thread 4-6 % less, the frame rate +2-3 %; against the build before batch 1 the main thread
  -3 to -5 % and that thread -4 to -8 %.
- Ports 710-714 (pgr4-nx's hand-off 5, commits cef59639..8487ca7c, every change exact, measured on the console by
  the balanced in-run A/B; PGR4's main thread host code ~11.2 -> ~7.5 ms a frame, core 3's host threads -30 %): the
  per-draw and per-setter switches gathered on hot lines (606, 609-611), the setters' headers asked for a call ahead
  (598), marked chunks taken blind (596), SetTexture's words as one group (607), the delta buffer not prefetched
  (594), acquire loads made plain; core 3: the stage's peek lead (599, 603) and texture prefetch (602), and the XMO
  (Opus) PCM store in sdk/src/audio/xma_context.cpp (decoded packets kept: any XMO title); 593's learning of
  unmarked chunks merged off (port 594's rule; ssasr_renut_host50_always_compare names a game's), 597, 601, 604/605
  and 612 off (no gain); the A/B lines' main and stage thread figures; BANJO_SWITCH_DIAG_CENSUS_RENDERER.
  Here: built for the Switch and the PC (pgr4-nx had built the Switch only); the PC run with the fast draws' verify
  94,261 draws checked, 0 differ; Ryujinx with the deltas', fast draws' and XMO store's verifies on: 60 fps, the
  delta layout guard's every change marked, the fast draws' pipeline-cache lines as in earlier verify runs.
- Port 715: the SDK's developer windows on L+R and the D-pad, and L+R+ZL's GPU A/B lap, off by default (the user):
  a player opens only the game menu (A+B+X+Y+L+R) and, on L+R+ZR, the system's controller applet.
- Port 716: the porting and rebasing prompts make game-code batch 1's per-game data (the counted run, the
  promotions refill and no-cache list, the lists from a console PGO run) and keep Katamari's out;
  tools/indirect_promotions.py --merge; tools/ult_port_sync.py skips Katamari's census lists.
- Ports 717-722 (FNV-NX v1.1, CypherNoodle/FNV-NX 6b932cf, audited and hardened): the game no longer freezes for
  good when the Switch keyboard opens (no presents while the applet has the display); no swap chain rebuild for a
  window notice on deko3d; dynamic resolution starts again after it was off and at a change of mode; one barrier
  before a resolve's host mip copies; STFS read guards; the DKSH variant tool keys GLSL by its bytes. Each with its
  key (on) where there is something to switch. LSFG, FSR 1, BOLT and FNV's own file and menu work left out.
- Port 723: docs/xdk-versions.md, the page the porting prompt points at: the XDK build of 35 ported games and the
  XDK library functions our ports have hand-written natives for, by build.
- Ports 724-727 (upstream ReXGlue v0.14.0, audited): a physical heap's release, decommit and protect under one
  hold of the locks (no failed allocation between them); XamTaskSchedule's real task handle and its close;
  paths through the longest matching mount and link; on the Switch the suspend semaphore posted only for a
  thread that waits on it. Each behind its key, on. Its GPU fixes are in the emulated renderer; two of them
  name gaps in Renut (MIN/MAX blend factors, vertex fetches past a buffer), recorded, not ported yet.
- Ports 728-731 (pgr4-nx's hand-off 6): FXAA and FSR 1 (Full and Lite) with the game menu's anti-aliasing and
  upscaling rows; uam's packed half precision (patch 15); a multisampled resolve straight into a cube face; LSFG
  frame generation (off by default; its cache made by the web installer from the player's own Lossless.dll) and
  the frame cap in steps of 5. Every new choice is in the game menu, in the twelve languages.
- Port 732: LSFG's shader cache read from sdmc:/config/lsfg first (one copy for every port and emulator; the
  user and naga), the port's own folder after it; the web installer writes it there.
- Port 733: the shared cache under sdmc:/config/lsfg/Cache/Deko3D/{Performance,Quality} (naga's layout: Cemu-nx
  keeps the Switch 2 shaders beside it in Cache/Drako3D); the web installer writes there.
- Ports 734-735 (ds2-nx 0.0.6 / 0.0.7): an after-frame hook on the audio worker and a guest-wait observer for a
  port's own audio fixes (ds2-nx's FMOD crackle fix uses them), and the game region from the chosen language (off).
- Port 736: the porting and rebasing prompts: a game below its target frame rate on the console gets hand-written
  natives until at least 10 % of its limiting game thread's console CPU time is in them.
- Port 737: LLVM BOLT for the Switch (docs/bolt-switch.md): the RENUT_SWITCH_BOLT layout (off), a patched llvm-bolt,
  BOLT's instrumentation with a Switch runtime and SD counter dumps, and the dumps to BOLT's .fdata on the PC.
  On the console (Katamari, plain build): main game thread -8 %, second game thread -17 %, fps +2-4 %.
  Over PGO + LTO with every function profiled: main game thread -0.3 %, render thread -4.6 %: ship PGO + LTO.
- Port 738 (pgr4-nx): the SDK's exception entry right after crt0 (`.text.unlikely.rex_exception_entry`) and out by
  an inline `svc 0x28`: in a binary over 128 MB a linker veneer in front of it overwrote x16 on every handled exception.
- Port 739 (Project G.E.C.K.): a machine copy's tail call keeps the guest stack pointer. Game-code batch 1 could
  leave it lowered, which crashed Fallout 3 at boot, when post_codegen.py ran twice on one tree. A port at ports
  663-738 makes its copies again.
- Port 740 (Project G.E.C.K.): the upscaler's shaders are made whichever pass runs first (a black picture before).
- Port 741 (blacklight_reswitch): frame caps of 35, 40, 45, 50 and 55 run at that rate on the Switch; they ran at 30
  or 60.
- Port 742 (blacklight_reswitch): frame generation's 25 x2 and 20 x2 with a frame less of latency.
- Ports 743-745: a generic pipeline kept 250 ms while its own is built (Project G.E.C.K.); no heap walk every five
  minutes, and the 10 s report can be turned off (blacklight_reswitch); longer submit runs as a build option.
- Ports 746-748: single Renut hooks switched off by key in a diagnostic build (Project G.E.C.K.); three tools that
  stopped a new port (N_PLUS-NX, Project G.E.C.K.); the hook table of XDK 2.0.6274 (N_PLUS-NX) and smaller items.
- Port 749: BOLT in the porting and rebasing prompts, after PGO + LTO.
- Port 750 (blacklight_reswitch): LSFG gets room for its compute jobs on the GPU queue (too few hung blacklight's
  console at the first generated frames), and 30 x2 has the lower latency too.
- Port 751 (Project G.E.C.K.): a port can list pixel shaders whose depth is tested before they run in draws that
  write depth (none listed in the base).
- Port 752 (Project G.E.C.K.): multisampled colour resolves drawn instead of made by the 2D engine (off), with a check
  that compares the two.
- Port 753 (pgr4-nx and the base): a PGO profile fits only sources at the path it was trained at; elsewhere GCC dropped
  most of it without a word. The configure stops on that now, one tool counts what a build lost and another gives a
  second PC the first one's drive letter.
- Port 754: natives/, every port's hand-written natives (281 of 29 games), with tools/natives_find.py to list the ones a
  new game's code can use. Both prompts take from it before any new native is written.
- Port 755 (game-code batch 3, part 1): cheaper store cards, dot products, unaligned vectors, interlocked loops, inlined string
  loops and stores that change nothing. Beautiful Katamari on the console: 7 % less CPU time on the main thread and over
  all threads. Take it with a code generation.
- Port 756 (game-code batch 3, part 2): the memory predictor. A game's data is fetched before it asks, by rules a search finds on
  the PC: with port 755 Katamari's main thread takes 28 % less CPU time (about 4 points of it its own hand natives), all threads
  17 %. Each game needs its own rules (docs/memory-predictor.md); the base's two rules files are Katamari's.
- Port 757: `rr6_frames_ahead = 2` is taken; it was offered but refused. The default stays 1.
- Ports 758-762 (NFSMW-Renut, StevensND's hand-off): 758, off by default, a heavy game thread shares the fourth core
  (`switch_thread_cores` takes "NAME=0xF@3") and Status Monitor's number keeps moving beside it (`switch_overlay_own_thread`); 759 marked deltas stay on past eight unmarked chunks, and a delta
  without marks carries changed constants only; 760 the interval memo rests where it answers nothing; 761 a 64x64 resolve
  is read back, games without command buffers, LSFG without the menu; 762 post_codegen warns over code that other versions
  of its steps processed.
- Port 763 (pgr4-nx): the memory predictor follows arrays of offsets that a base is added to (`rel`), and its search can look for an
  earlier place to ask in any function (`--earlier N`). PGR4's rules made with both: audio thread -5.8 %, main thread -1.9 %.
- Port 764 (game-code batch 4, the generated code): 16 % less game code for the same work (stack addresses, card marks, indirect calls, text
  loops, tiny calls). Take it with a code generation.
- Port 765 (game-code batch 4, the runtime): a game's semaphore polls and releases answered at the import, and the runtime's 700 busiest
  variables side by side. Both ports on the console, Beautiful Katamari: draw thread -9 %, main thread -5 %, all threads -6 % CPU time.
- Port 766: release builds (LTO) link again; they stopped at `undefined reference to rex_quiet_base` since port 764.
- Ports 767-770 (upstream ReXGlue v0.15.0): 767 XMA sounds that start in the middle of their buffer, or whose offset is past its end;
  768 a switch's number of cases is exact (`codegen_switch_bound_straight_line`, on now; every switch of 17 games compared); 769 the
  jump table reader; 770 the command ring tells the game its position before it waits. 768 and 769 take effect at the next code
  generation.
- Ports 772-773 (from pgr3-nx): a warning when a game links D3DVertexDeclaration_GetDeclaration and the port has not bound its hook (wrong
  vertex layouts: PGR3's striped car lights; PGR4 has it unbound too), and tools/tiny_calls.py leaves out functions that name an inline leaf.
- Port 771 (game-code batch 5): store checks in a straight line and four smaller ideas. Beautiful Katamari at the console's normal clocks,
  plain builds: main thread -5.4 %, draw thread -6 %, all threads -3 % CPU time; about half of it to expect in a trained release.
  `tools/console_scenes.py` compares builds over whole scenes, to a third of a per cent.
- Ports 774-777 (from edge_of_time_nx, the Switch port of Spider-Man: Edge of Time): 774 a vertex buffer bind of deko3d's that could write
  past the command memory (a rare GPU fault); 775 the game's sound calls and the decoder change only their own fields of a sound (changes
  got lost before); 776 the skipped GPU waits know the images the renderer's own passes read; 777 an emptied slot's size, and the exit. All on,
  each with a key (777's exit part has none).
- Port 778 (game-code batch 6): the guest registers' place fixed in x27 for all game code, vector stack slots addressed directly, and no more
  registers handed over that the last call destroyed. Beautiful Katamari's main thread -1.1 %. Host code of a port that calls the game through a
  PPCFunc pointer has to go through `rex::ppc::CallGuest` now (a build with RENUT_FIXED_CTX_CHECK finds the ones that do not, while the game runs).
- Port 779, the trail: the memory predictor learns a game's order by itself. The game's threads write down where they are, and a helper thread on
  a free core fetches what came next the last time round. Beautiful Katamari's main thread -4.9 % on top of its own rules, at normal clocks.
  A port needs its list of loads (`tools/trail_tune.py`, a recording or just the recorder's live list): docs/memory-predictor.md. A game without one
  gets no helper. `tools/prefetch_ahead.py --retune` gave two rules of one kind at one load the same numbers: fixed.
- Ports 780-785 (from pgr3-nx: its render-thread speed-ups, all on): 780 a kick's vertex conversions and fetch copies on another core
  (render thread -4.8 % and -3.0 % in PGR3); 782 the draw runs follow the thread that draws (-3.3 %: they had never run there; look for "0 runs
  of 0 draws" in your 10 s line); 783 prefetches into the L2 and no needless viewport calls (-1.7 %); 784 a framebuffer made again no longer
  makes the render thread wait; 785 a deeper capture pool. Port 781, found while checking them: a submit could go to the GPU before its memory
  was clean when two threads waited for the ring cleaner together. Rare, in every port since the command stage.
  782 also closes a hole of port 650's draw runs: an item another thread pushed while a run was being opened could be overtaken by later
  draws (1 in 240,000 under load). Both have a test that runs the program's own code with several threads.
- Port 786 (game-code batch 7): the main thread's hottest loops. A loop that clears flags costs a third less, words read back from a vector on the
  stack no longer wait for the cache, and vectors put together from two or three stored words do not either. `tools/prefetch_price.py` says what a
  game's prefetches cost it on the console (Beautiful Katamari's main thread: 6.9 % of its time), and the rule search charges for them now.
- Port 787, fans: the memory predictor's helper fetches whole objects. The game's thread writes down which object it is at, and the helper asks for the
  listed places of the ones that come next; before, the game's own thread asked for them and stood waiting at its prefetches. Beautiful Katamari's thread
  makes a third of the prefetches it made. `tools/trail_tune.py --fans 3` finds a game's fans.
- Port 788 (found by pgr3-nx), **take it with port 778**: `rex::ppc::GuestToHostFunction` entered the game without its registers in x27. A game that uses
  Direct3D's InsertCallback crashed in its first frames on the Switch; Beautiful Katamari does not use it. `tools/fixed_ctx_check.py --leave-out` passes
  over a second program in the same executable.
- Port 789 (found by pgr3-nx), **take it with port 778 and make the game's code again**: on the Switch a few floats came out of a vector stored long before
  instead of the stack (PGR3's car fell through its track; 7 of Beautiful Katamari's 702 places were wrong). The check build that should have seen
  it, RENUT_LATE_FORMS_CHECK, compared nothing on the PC: it does now, in PC and Switch builds, and says how many values it compared. A run of it made
  before this port proves nothing about RENUT_STACK_VECTORS.
- Port 790: the memory predictor as the console wants it. The fans of port 787 are out of Beautiful Katamari's list: they made its main thread 11.7 %
  slower, where the model had said 2.6 % faster. With the list before them the main thread is 7 to 9 % faster than at port 773 (four runs against three, normal clocks).
  The helper takes less of its core: two threads followed instead of three, half as many wake-ups, and its own table fetched early (18 % of a core -> 16 % timed with the first two; 14.3 % with all three). The model's price
  of a prefetch is back to what it was before port 786: **rules searched with a base between 786 and 789 should be searched again**, and no list goes into a
  release that the console has not timed.
- Port 791: the predictor's helper reads smaller tables (13.2 % of a core on the console; port 790 had 14.3 %, the fans 27 %), and one rule is out of Beautiful Katamari's list: it made Ryujinx end the game in the demos
  (the Switch steps over such a read). In a port whose rules have `list` or `via`: the console profile's line "look-aheads' reads" names a function whose guesses
  miss by the hundred; a rule like that costs more than it brings, and no Ryujinx run gets past it.
- Port 792 (pgr3-nx's finding): the Switch profile's shares, "CPU total" and "game fps" read high by the time its own report took (about 8 % in
  Beautiful Katamari's demos with the stack sampler on; PGR3's race showed 52.9 "fps" against a real 20). Its intervals now run from the last read.
  A thread's ms a frame and tools/console_scenes.py's CPU seconds were right before too. Key `switch_profile_exact_interval`.
- Port 793: the trail judges its own asks on the console. In PGR3 it made the main thread 2.4 % slower although it learnt its order fully; every
  five minutes the helper now times each followed thread with and without its asks, and stops a thread's trail where they do not pay ("[trail]
  judged" in the log). Beautiful Katamari: the main thread keeps it, two smaller threads stop, all threads 3.9 % less CPU than at port 791. A
  port whose threads are all judged off should take the trail's loads out of its list. Both prompts also say where a release's DKSH cache comes
  from (the console's own record) and that a rebase never merges prefetch_ahead.txt.
- Port 794 (pgr3-nx's GPU round and its other universal changes, the user: "port over all the gpu improvements and other improvements from
  pgr3"): on the console pgr3-nx's GPU frame went from 29.77 to about 25.6 ms (-14 %) with the same pixels. On here: uam patches 16 (vertex
  fetches), 17 (dFdy, which was always 0) and 18 (the instruction order), SMAA's edges from three samples, packed vertex formats, raw vertex
  inputs (tools/deko3d_glsl_opt.py rawvin; tools/deko3d_variant_cache.py --raw-inputs), the pass jumpsel, a texture wait for a file read still
  writing it, the game's own 3D height (banjo_renut_game_3d_height), vupkd3d128 type 6's exact form, the input script's test keys. Off: the
  post hand-over (its proof knows one PGR3 shader), the view test, the cube by halves, the diagnostics, negabs (docs/off-by-default.md 26).
  **A shader package and DKSH cache made before this port still work, without the gains: make both again** (the cache with --raw-inputs from a
  list this build wrote). A release's GLSL package comes from its installer: the installer's pass list has to be this tool's for players to get
  the raw inputs. Beautiful Katamari on the console: the same GPU time in its demos within 0.5 % (its frame is not what these change),
  the same pictures.
- Port 795: pgr3-nx's three profile tools (tools/profile_run_breakdown.py, profile_insmix.py, profile_load_chains.py), with --syms for a stripped ELF.
- Port 796: a tiled frame's resolves (Beautiful Katamari: four 320-pixel strips, colour and depth, at 4x MSAA) no longer decompress the whole
  multisampled depth before every strip: a resolve's clear waits until the strips after it are resolved, and strips side by side are resolved as one
  (`renut_resolve_clears_held`, `renut_resolve_joins`, A/B 620 and 621). The same pixels. Katamari's depth resolves -21 % of their GPU time with
  the first alone (the owner's clocks); the joins wait for their console timing.
- Port 797: with port 796's held clears, the clears of strips side by side with the same targets, flags and values are
  made as one clear of their union (Beautiful Katamari's four 320-pixel strips at 4x MSAA: one whole-target clear;
  `renut_resolve_clear_joins`, A/B 622). The same pixels, but **off by default**: on the console the GPU took 0.2 ms a
  frame more with the joins (20.68 against 20.47 ms, Katamari at 4x MSAA, 2026-12-17).
- Port 798: measurement switches for the prefetch rules: `RENUT_PREFETCH_AB` (CMake, off) builds the rule groups of
  app/src/cpu/hot/prefetch_ab.txt to follow the in-run A/B (targets 630-639; a normal build makes the same machine
  code), `RENUT_PREFETCH_FAR` (on, as before; off leaves the rules' far offsets out), and `prefetch_tune.py --keep`.
- Port 799: the memory predictor's knobs (app/src/cpu/miss_model.h, tools/miss_replay.cpp flags); their defaults are
  the old model.
- Port 800: Beautiful Katamari's 267 job-thread hot roots compiled at -O2 -fno-tree-pre (app/src/cpu/hot/banjo_hot_opt.inc,
  GCC only, exact: the same floating-point rules as -O3; CMake `RENUT_HOT_OPT_ROOTS`, on). Console ABBA: main -0.75 %,
  job pool -1.0 %, render -4.3 %, all threads -2.5 % of CPU. Measurement options, off: `RENUT_HOT_OPT` (extra options
  for the hot units) and `RENUT_HOT_NATIVES_O3`. Its fix: the post pass's hook readers (hook_bypass_check.py,
  direct_calls.py, leaf_dead_stores.py) skip the list, which had cost Katamari 243 localized copies on a regeneration.
  The list is Katamari's: a port deletes it or sets `RENUT_HOT_OPT_ROOTS=OFF` (docs/porting-a-360-game-prompt.md).
- Port 801: the prefetcher trail's entry in four instructions and no branch: every thread's trail pointer starts at a
  shared idle ring instead of null, and every ring lies on a megabyte so the store's own post-increment wraps it
  (CMake `RENUT_TRAIL_SHORT_WRITE`, on; off: the six instructions with the null test). A hand-over that a write under
  way undid is made again. Katamari on the console, the same helper mode: main -1.0 %, render -2.7 % a frame.
- Port 802: a detected jump table whose entries, after a run of targets inside the function, reach an address before
  the function's start is rejected as a whole (the bctr dispatches through CTR) instead of sending the later selectors
  to the default trap, and a `[[switch_tables]]` entry can name a `selector_mask` applied to the index register (a
  table indexed by a bit field). Key `jump_table_reject_earlier_target` (codegen toml, default false: the base's rule
  stays); `selector_mask` absent = no mask, and a mask of 0, a negative one or one wider than 32 bits is ignored with
  a warning. From tekken6-nx 24031519, where Tekken 6's tables that end in an earlier function were cut short and its
  bit-field tables went to the wrong case.
- Port 803: `thread_pulse_latch_names` (comma list of guest event names, default empty = off): a PulseEvent that finds
  nobody blocked or armed is remembered and the next blocking wait on that event returns at once; a zero-timeout poll
  never takes it, and at most 64 pulses are kept. Needs `thread_event_pulse_exact` (port 404). From tekken6-nx
  24031519, where Tekken 6's rain jobs pulse RainCondvar with no lock and froze at 0 fps when the pulse came before
  the waiter was armed (that game's toml names RainCondvar).
- Port 804: `vfs_log_throttle` (default true): a path that fails again and again is logged at its 1st, 2nd, 4th,
  8th... failure only (ResolvePath's two 'no device' lines and NtCreateFile's failure line). Nothing the game sees
  changes; false logs every failure as before. From tekken6-nx 24031519, whose streaming thread probes cache:\ about
  once a second and lost up to 12 ms of that thread to the SD card log writes (its console profile).
- Port 805: `banjo_forwarder_program_id` also takes "auto": the running process's own id is the forwarder when it lies
  outside the 01... range of system and retail titles (or is a Sphaira forwarder of this NRO), so every player's
  forwarder gets the four-core main.npdm without the port knowing its id. The default is unchanged, "auto" is opt-in;
  under title takeover nothing is written, and an id of 0 or a failed svcGetInfo writes nothing (the source would have
  written /atmosphere/contents/0000000000000000). From tekken6-nx 24031519.
- Port 806: `input_handheld_player_one` (default false: the base's numbering stays): in handheld mode with the
  handheld pad connected it is player 1 and the wireless controllers No1-No3 are players 2-4, so after undocking the
  console's own Joy-Cons are no longer player 2 (a player's report). Not read when port 694's console-mode pairing
  plan numbers the pads. From tekken6-nx 24031519.
- Port 807: `input_lr_zr_controllers` (default true: the applet opens as before, init only): false lets the L+R+ZR
  shortcut reach the game instead of opening the system's controller applet (a Tekken 6 player's combos opened it
  mid-fight). Port 694's lost-controller applet request is not affected; the source's game-menu Controllers row is not
  taken. From tekken6-nx 24031519.
- Port 808: `xam_all_users_signed_in` (default false: off): user indices 0-3 answer as the console's one signed-in
  profile (same name and XUID) through every XamUser call, with no guests, so a second controller no longer makes an
  unsigned user 2. Indices 4 and up are never signed in. It replaces `xam_guest_signin`'s guests, which Peggle 2 and
  ilomilo need, so a game's toml turns it on (Tekken 6's does). From tekken6-nx 24031519, where the game answered 'the
  gamer profile has changed' in a loop.
- Port 809: `xam_gamer_picture_transparent` (default false: off, it changes a game's picture): a gamer tile
  XamUserReadGamerTile has no picture for is filled transparent black instead of opaque white; the own-picture and
  tile-id paths are untouched. From tekken6-nx 24031519, which drew a white square beside the player's name.
- Port 810: `xma_frame_guard` (default true): before XmaContext::Decode copies a frame, `FrameFitsCopy` checks that it
  starts past the packet header, is at least its own 15-bit header long and ends inside the data halves and the frame
  buffer; a frame that fails is skipped like 'no bits to copy'. Valid audio is copied exactly as before; false copies
  as before. From mua-nx 53c8f885, whose first level crashed the PC build in memcpy after FFmpeg 'broken frame'
  errors.
- Port 811: `mua_xma_stop_at_buffer_change` (default false: off): an XMA decode pass stops where the read enters the
  other input buffer and decodes the new buffer from the next kick. Off because a game that fills both buffers first
  and kicks once would wait for its next kick (MUA's toml turns it on). From mua-nx 53c8f885, for Marvel: Ultimate
  Alliance's sped-up music; its notes say the PC runs showed no change, so this is not proven the cause. The source's
  other XMA switches and diagnostics are not taken.
- Port 812: `kevent_guest_reset` (default false: off, it writes guest memory for every manual-reset event): the KEVENT
  header's signal state is kept in step with Set, Pulse, Reset and Clear, and before a wait a 0 there while the host
  event is still signalled resets the host event (the game's inlined KeResetEvent). The header is touched only while
  it carries this event's stash, and a Set from another thread in between is not lost. From mua-nx 53c8f885, whose
  stream thread re-read stale request slots into the music's XMA buffers (MUA's toml turns it on).
- Port 813: three correctness fixes in tools/localize_native.py: a member's calls of itself count for its outside
  callers' masks (a recursive member lost its r3 write-back), port 709's inline card mark keeps its flush and return
  when the stores go, and shared_returns and call_joins move no write-backs onto a label that has another label right
  above it. `LOCALIZE_MUA_FIXES=0` in the environment puts the earlier rules back (default on). Takes effect at a
  port's next localize run. From mua-nx 53c8f885 (MUA Gold's startup crash); its REX_MUSTTAIL change is not taken,
  port 623's untail() covers it.
- Port 814: tools/hot_eligible_batch.py keeps the addresses of '# out: ADDR' lines off the batch, as
  switch_hot_bulk.py does, so the batch no longer puts such a function back and trips the hot guard. No key. From
  mua-nx 53c8f885.
- Port 815: new tools/copy_writeback_check.py: a read-only check of the copies tools/localize_native.py writes
  (app/generated/hot/n_*.h) that reports a changed register a caller reads after the return and was not written back,
  using tools/reg_liveness.py. Found port 813's first bug. Run by hand after a localize run; exit status 1 when it
  reports anything; `--root DIR` names the tree. From mua-nx 53c8f885.
- Port 816: tools/deko3d_variant_predict.py can predict variants that differ only in the game's boolean shader
  constants: `--bool-swaps N` (default 0) adds each known record with the N commonest whole boolean vectors, and
  `--bool-independent` (default empty) adds every combination of a group's bits. Nothing is added without them;
  offline tool. From mua-nx 53c8f885, where 21 of 327 records the DKSH cache lacked equalled a known record but for
  these words.
- Port 817: tools/pgo_profile_check.py replaces a quoted `-fprofile-prefix-path` whole (Ninja quotes it when the path
  has a space), so the check build no longer fails in a folder like 'Tekken 6'. Tool fix, no key. From tekken6-nx
  24031519.
- Port 818: tools/renut_release_shaders.py `--keep` also reads a plain .txt list, one {vs|ps}_<xxh3>.bin per line
  (Tekken 6's 964 vertex shaders its installer cannot read). Blank lines and # comments are skipped; a bad line stops
  the run with its file and line. JSON works as before. From tekken6-nx 24031519.
- Port 819: tools/switch_shaders.ps1 uses the interpreter in the environment variable `PY` when set (unset: the old
  path). From mua-nx 53c8f885, whose PC has Python 3.11.
- Port 820: `RENUT_VERTEX_INPUT_PSIZE` (a define, default 0 here): PointSize 0-2 become vertex inputs at locations
  29-31 in the translator and the host. Needed by a vertex shader that reads PSIZE as an input (MUA's particle.igb
  shader: it was left out of the cache and its particle draws were skipped). With another set that takes 29-31 it is a
  compile error. Takes effect at a port's next shader-cache rebuild with the host rebuilt. From mua-nx 53c8f885, where
  the define is 1.
- Port 821: `banjo_renut_composite_min_width` (default 0 = any target counts, range 0-8192): the frame's final
  composite, which SMAA, FXAA and the HUD scaling follow, must write a target at least that many guest pixels wide.
  From tekken6-nx 24031519, whose copy shader also copies into 1024x576 targets in dialog screens, so SMAA ran on the
  wrong draw (its toml sets 1280).
- Port 823: `renut_cube_twin` (default false: off) and `renut_cube_twin_max` (64, range 1-1024): a 2D texture a shader
  samples as a cube gets a cube made of it, its image on all six faces, instead of the null cube. Needs a shader
  package made with the translator's cube flags (shaderFlags bits 4 and up; old packages are valid and unchanged).
  Twins are refused for stacked, render-target, GPU-written or non-2D textures. From tekken6-nx 24031519 (Tekken 6's
  Azazel crystal body). Fix 5702a3606: the two keys were defined inside a namespace while draw.cpp declares them at
  file scope, which failed the Switch link; they moved to file scope and the Switch build linked.
- Port 825: `RENUT_HOT_LD_BY_NAME` (CMake option, default ON): when the build folder's path has a space,
  app/CMakeLists.txt gives switch-hot.ld to the linker by name in switch.specs instead of a full path that was split
  at the space. A path without a space is never changed; OFF writes the full path as before. From tekken6-nx 24031519.
- Port 830: On the Switch the system keyboard (swkbd) took the console down (fatal in hid, 0x10801, kernel
  LimitReached) when the System memory pool had too little free (pes13-nx: failed at 3.2 and 3.375 MB, worked from 3.6
  MB). The keyboard request now asks the System pool's free bytes first and opens the game's ImGui keyboard below the
  limit; that keyboard is now an on-screen grid the controller or touch drives (D-pad or left stick move, A types, B
  erases, X space, Y changes layer, + accepts, - cancels). Keys `switch_software_keyboard_min_system_free` (3800000; 0
  = always the system keyboard, as before) and `switch_pad_keyboard` (true; false = ImGui's text box, as before). An
  unreadable pool counts as enough. No picture changes. From pes13-nx f44d36ae (GPL-3.0); its pool/preflight log files
  and the SaltyNX interplay are left out. Test tools/tests/keyboard_rules_test.cpp passes; compile-checked only.
- Port 831: `switch_saltynx = false` in the settings file next to the NRO turns the SaltyNX overlay blocks (NX-FPS,
  ReverseNX) and the raising of the process session cap off from the start (pes13-nx found them part of a fatal in hid
  when the system keyboard opened). The key is read straight from the file at start, so a restart is needed. Default
  true = the old behaviour; a missing, unreadable or over-long file leaves it on. From pes13-nx f44d36ae (GPL-3.0).
  Test tools/tests/saltynx_key_test.cpp passes; compile-checked only.
- Port 832: Without hbloader (an emulator running the NRO) the guest window's views were mapped with the
  current-process pseudo-handle, which Eden refuses (0xE401 on every svcMapProcessMemory). The pseudo-handle is now
  copied over IPC to ourselves (a session pair and a helper thread) to get a real handle, once, from RexGmInit. Build
  define `REX_GM_SELF_HANDLE`, 0 by default; not tested on Ryujinx or a console, which run as before. Any failure
  keeps the pseudo-handle and the helper's wait times out after 2 s. From pes13-nx f44d36ae (GPL-3.0). Test
  tools/tests/self_handle_test.py passes; compile-checked with the key 0 and 1.
- Port 833: tools/localize_native.py reads the final tree's store-card runs as the code they wrap: the
  `REX_CARD_FLUSH_G(); <statement>` wraps and mark lines no longer hide a function's returns and calls from the index
  (INDEX_FORMAT 15, so a cached index is made again once). Environment key `RENUT_LOCALIZE_CARD_RUNS`, 1 by default (0
  = the lines as they are before the port). A wrap that cannot be read is left as it is. From pes13-nx f44d36ae
  (GPL-3.0). Test tools/tests/localize_card_runs_test.py passes, with the other localize_* and card tests.
- Port 834: Float constant groups a game writes with no dirty mark are compared at each capture with the last
  capture's and marked by the delta chain when they changed (PES 2013 writes the vertex shader's c0-c3 unmarked, so
  its 2D draws took another pass's values). Keys `pes13_renut_unmarked_vs_groups` and `pes13_renut_unmarked_ps_groups`
  (hex masks, bit 63 - group), default "0" = off; a game's toml turns them on after renut_delta_layout_guard (port
  391) trips. A malformed mask turns the feature off. From pes13-nx f44d36ae (GPL-3.0); its 21076 layout constants are
  left out. Test tools/tests/unmarked_groups_test.cpp passes; compile-checked only.
- Port 835: OFF by default. Key `pes13_offscreen_scale`: with it on, a render target that is not 16:9 within 1/16 or
  is under 640x360 takes the shadow maps' scale (only when the shadow maps do not follow the resolution), so PES
  2013's shadow pass and crowd atlases no longer mix 1x and 1.5x sources (docked 1080: no player shadows, empty
  crowd). It changes the scale of targets a game draws, so a game's toml turns it on; switching it remakes the
  targets. From pes13-nx f44d36ae (GPL-3.0). Test tools/tests/offscreen_scale_rule_test.cpp passes; compile-checked
  only.
- Port 836: tools/renut_shader_dump.py gets `--scan <file> ...` (with `--scan-max-mb`, 1024): shader containers packed
  at any byte in a game's data archives (PES 2013's dt04.img) are found and written as {vs,ps}_<xxh3_64>.bin beside
  the others. Nothing changes without the option. Missing or oversized files are skipped. From pes13-nx f44d36ae
  (GPL-3.0). Test tools/tests/shader_dump_scan_test.py passes.
- Port 837: Build tools off Windows: tools/zxcb_pack.cpp gets a plain POSIX main (the Windows wmain is kept), `--dxc`
  of tools/deko3d_host_shader.py takes a command (`wine dxc.exe`), and tools/deko3d_shader_package.py reads the zstd
  program from the environment variable `ZSTD` (unset = as before). Windows builds are unchanged. From pes13-nx
  f44d36ae and chaves-kart-nx ba1399a (both GPL-3.0). Test tools/tests/tool_portability_test.py passes, as does
  peer_round_1212_test.py; the POSIX branch is compile-checked only.
- Port 838: the trail's judge keeps a thread's trail only for a 1.5 % gain (`memory_trail_judge_gain` 15, was 5). At
  0.5 % it kept Katamari's job thread F8000078 on noise (-1.1 to 0 % in six runs), and that thread's asks made the job
  pool 2.5 % slower in the runs where it was kept (8.10 against 7.90 ms a frame); with 838, 7.78 ms in two runs.
- Port 839: `memory_trail_choose_by_gain` (on): the trail's helper follows the threads its asks are worth most to, CPU
  share times the judge's last measured saving (unjudged threads count 3 %). Console: main -0.9 %, job pool -2.0 % a
  frame.
- Port 860: The three inline asm blocks of the quiet store cards (REX_QUIET_CARDS) now list x16 as clobbered next to
  x17: in a large NRO the generated functions can be more than 128 MB from RexQuietCardMark, and the linker's veneer
  builds its target in x16, so a value the compiler kept there was read back as the veneer's address (watchdogs-nx
  found it on a 190 MB .text). No key. From watchdogs-nx 30c3e787 (GPL-3.0). Test
  tools/tests/quiet_card_clobber_test.py fails 3 of 3 blocks before the port, 0 after. Built
  with the push to port 901 and run in Ryujinx (Katamari, no errors).
- Port 861: tools/deko3d_glsl_opt.py: pass_fetchconv's raw-read fold checked its uses with a '^' pattern that never
  matched after a variable's name, so it folded only reads nobody used; the anchors are gone. The fold is exact and
  now acts on shaders with the unmasked `>> 16u` / `>> 13u` form, **so those shaders' text and DKSH keys change:
  rebuild the cache once after the next sync**. Environment key `RENUT_GLSL_FETCHCONV_RAW` at package time, on (=0:
  the old answer). Reads used whole or by `& 255u` stay unfolded. From watchdogs-nx 6382280f (GPL-3.0). Test
  tools/tests/fetchconv_raw_fold_test.py passes, with four unchanged tests; no uam compile of a changed real shader
  was checked.
- Port 862: New GLSL pass `pwl_exact` in tools/deko3d_glsl_opt.py: the Xenos PWL gamma decode and encode blocks
  (compares and selects) become branchless max / min of fma lines, bit-exact. Checked with numpy over every float32 of
  [0, 1] (1,065,353,217 inputs, 0 differ for decode and encode). Environment key `RENUT_GLSL_PWL_EXACT` at package
  time, on (=0: shader text as before); **shaders with the block change text, so rebuild the DKSH cache after the next
  sync**. A block is replaced only when its temporaries occur nowhere else. From watchdogs-nx 3c02292f (GPL-3.0). Test
  tools/tests/pwl_exact_check.py passes; not run on a console or uam.
- Port 863: The readable memo of the vertex fills (port 260) is kept under the heap's and the 16 MiB chunk's
  page-access generation instead of the whole process's, so a game that frees or decommits memory every few frames no
  longer loses every kept answer each time. Each heap has its own counter and one per 16 MiB; the process-wide counter
  is raised as before. Key `renut_readable_memo_chunks` (cvar, on, read once at start; false = the old counter). From
  watchdogs-nx (2026-12-05, Wave 26/27). Test tools/tests/access_gen_rule_test.cpp: 1,877,471 random operation and
  query pairs, 0 failures; built with the push to port 901, run in Ryujinx and on the
  console with Katamari (no errors; not timed on its own).
- Port 890: the shader translator writes getGradients' destination (ncaa14-nx 14df6486). It used to return early for that
  fetch, so the destination kept whatever the register held; NCAA Football 14's jersey numbers faded wrongly (faint). Now a
  pixel shader gets (ddx_coarse(s.x), ddy_coarse(s.x), ddx_coarse(s.y), ddy_coarse(s.y)) and a vertex shader zeros, as the
  SDK's own translators do. On by default; `RENUT_RECOMP_GRADIENTS=0` in the translator's environment leaves it out. **A
  shader package made before this port keeps the old text: make it again** (the DKSH cache re-keys). Katamari's package and
  cache were made again after it.
- Port 891: a negative D-form displacement wraps at 32 bits on the Switch (ncaa14-nx cce4e0bf). REX_ADDR_D (base + zext(reg)
  + disp) now computes base + (u32)(reg + disp) for a negative displacement, as the 360 and the Windows / Mac branch do; a
  positive one keeps the split form. NCAA Football 14's sub_8247E128 reads -4(r9) with r9 near 0, which faulted below the
  guest window. Costs one 32-bit add per access with a negative displacement (measured on one guest function built with
  devkitA64: 62 instructions with the old split form, 63 with this). On by default; a port's compile definition
  `REX_NEG_DISP_SPLIT` brings back the split form. Takes effect at a port's next code generation. Goes with port 892.
- Port 892: the 0xE0000000 view's last page wraps to physical page 0 on the Switch (ncaa14-nx cce4e0bf). The view starts 4 KB
  into the file, so its last page had no backing and faulted; it is now mapped in two parts, the overhang from the start of
  physical memory, as on the 360 and the PC. Key `memory_physical_view_wrap` (default true); false maps it flat as before. A
  failed overhang mapping is logged and the view stays as before.
- Port 893: a fiber switch with no current fiber is refused, and Destroy clears only its own pointer (ncaa14-nx da7506b7,
  from upstream rexglue-sdk 3dcc18b). In the POSIX fiber backend (Linux and macOS hosts only; the Switch build and Windows
  use other fiber code) SwitchTo from a thread with no fiber context logs and returns instead of faulting, and Destroy
  clears the thread-local current-fiber pointer only when it points at the destroyed fiber. Key `fiber_guard_no_context`
  (default true).
- Port 894: a write that grows a host file updates its entry's size (ncaa14-nx da7506b7, from upstream rexglue-sdk 3dcc18b).
  Directory listings and size queries gave the size from when the entry was made, so a save the game had just grown looked
  short. A write that ends past the cached size now refreshes it (a rewrite in place costs nothing extra). Key
  `host_file_size_update_on_write` (default true).
- Port 895: OpenFile looks its path up in canonical form, so "dir\." opens dir (ncaa14-nx da7506b7, from upstream
  rexglue-sdk 3dcc18b). It used to look for a child called "." and answered STATUS_NO_SUCH_FILE; NT resolves "." and ".."
  first. Key `vfs_open_canonical_path` (default true); false uses the path as given.
- Port 896: XamCreateEnumeratorHandle makes an empty enumerator, and XMPCreateTitlePlaylistEnumerator answers (ncaa14-nx
  da7506b7, from upstream rexglue-sdk 3dcc18b). The call was a stub that always refused with INVALID_PARAMETER; it now returns
  a handle whose XamEnumerate answers NO_MORE_FILES (a console with nothing to list), and XMP message 0x00070025 answers
  success. For NCAA Football 14's custom-soundtrack playlist. Keys `xam_create_enumerator_empty` and
  `xmp_create_title_playlist_enumerator` (both default true). **A game that got 87 from this call before (PGR4's marketplace
  or DLC check) now gets a valid empty enumerator and takes NO_MORE_FILES as "no items"; this was not run on a console.**
- Port 897: StfsCreateDevice mounts the utility (cache) partition on a host folder (ncaa14-nx da7506b7, from upstream
  rexglue-sdk 3dcc18b). The stub only returned success, so a title that links cache: to the partition found no device. It
  now mounts \Device\cache<N> on a writable folder under the user data root (at most 8 mounts); any failure is logged and
  answered with success, as the stub did. Key `stfs_create_device_utility` (default true).
- Port 898: NtReadFile tells the completion ports after it writes the I/O status block, as NT does (ncaa14-nx d8487015).
  XFile::Read used to notify the file's ports and signal the file first, so a waiting thread could see the status block
  still at STATUS_PENDING (NCAA Football 14's white helmet shells, texture reads whose waiter saw nothing read). The
  notification is now XFile::CompleteIo, called after the status block and the event. Key `ncaa14_io_complete_after_iosb`
  (default true); false notifies inside the read as before.
- Port 899: on deko3d the missing-input stream sits on a free vertex buffer 0-15, not slot 16 (ncaa14-nx, finding 23).
  deko3d has vertex buffers 0-15 only, so the zero stream of `keflings_renut_missing_input_w1` on slot 16 never reached the
  shaders and the inputs read (0, 0, 0, 0); NCAA Football 14's facemasks, skinned by blend weights their declaration lacks,
  collapsed. The stream now takes the highest vertex buffer the layout leaves free (slot 16 if all sixteen are used). Key
  `ncaa14_deko3d_zero_stream_slot` (default true); other backends are not changed. Not run on a console. Pipeline lists and
  shader packages made before keep slot 16 for such elements and are rebuilt for them as pipelines are met again.
- Port 900: tools/ssasr_native_gen.py's raw-copy rule knows every element view of a vector register (ncaa14-nx). An lvx / stvx
  pair copied as raw bytes ignored writes through the s8, s16, s32, u64, s64 and f64 views and some store forms (a vpkd3d128
  float16 pack, a vctsxs), so the stvx stored the loaded bytes (NCAA Football 14: 46 such spans in 38 of 4,436 bulk copies).
  The rule now knows all views; a longer write list can only shorten a raw span. On by default; the environment variable
  `SSASR_NATIVE_VEC_VIEWS=0` gives the old rule. Takes effect when post_codegen.py regenerates a port's ssasr natives (the
  base's list is empty by default).
- Port 901: a Switch build without NVK links libz only when the portlib has it (ncaa14-nx, finding 13). With
  `REXGLUE_SWITCH_NVK=OFF` the rex::nvk interface library and plume's no-NVK branch linked z unconditionally, which stopped
  a devkitPro without switch-zlib at "cannot find -lz"; ncaa14-nx found nothing in that link needs it. Both now test for
  portlibs/switch/lib/libz.a, as the base does for zstd (port 194). No key; build tooling only.
- Port 902: LSFG frame generation's GPU work a third smaller, the same output (the user, 2026-12-17: "work on reducing
  the GPU usage of LSFG"). The chain's 100 compute dispatches go in waves by what they read and write, 41 waits a
  generated frame instead of 84 (`renut_lsfg_waves`, A/B 640). Where the generator works at the display's size
  (handheld) its last pass writes the generated frame straight into the image the present thread shows
  (`renut_lsfg_direct_out`, 641), the present thread shows the real frame from the generator's history image
  (`renut_lsfg_real_from_history`, 642) and Renut draws its picture straight into that history image
  (`renut_lsfg_draw_into_history`, 650); docked, the present thread's blit scales the generated frame straight into the
  swap image (`renut_lsfg_scale_at_present`, 649). Beautiful Katamari handheld on the console: 7.39 -> 5.13 ms of GPU a
  real frame (-31 %; waves -0.62, direct out -0.40, real from history about -0.68, drawn into history -0.43), the same
  pacing; `renut_lsfg_check` byte checks on the console (30) and in Ryujinx (181, handheld and docked) found no
  difference. Docked is not timed. Six smaller cuts measured nothing and were left out at the user's word (A/B 643-648
  unused).
- Port 903: LSFG's docked copies cut, the same output (the user: "Docked pair", then "just run it in handheld its
  fine"). Docked (the generator below the display's size), Renut draws its picture by turns into one of two images of
  the swap images' format and the present thread shows the real frame from there, so the display-sized copy on the
  game's queue is not made (`renut_lsfg_draw_into_slot`, A/B 652); same-format, same-size copies go through the 2D
  engine's unfiltered blit, not the copy engine (`renut_lsfg_blit_copies`, A/B 653). Both on; handheld's forms are
  unchanged. Console, Beautiful Katamari on the handheld screen through the docked code path at 720p
  (`renut_lsfg_max_height` 540): all of LSFG 4.70 -> 4.01 ms of GPU a real frame (-15 %; 652 -0.43, 653 -0.12), the
  same pacing; byte checks on the console (17) and in Ryujinx (docked 1080p 32, handheld 58), none different. A
  docked console at 1080p is not timed. A/B 651 stays unused (a swap-image form libnx cannot do).
- Port 904: a positive D-form displacement's address is made as base + r once, a pointer an empty asm hands back
  unchanged, plus d (the user: "891 ... adding a cost, try and optimise this so the cost is less"). GCC no longer folds
  d into the index, so every access off one register shares the one add and carries d as its immediate; the same
  address as before, and port 891's 32-bit wrap for a negative d stays. Switch template only; it takes effect at a
  port's next code generation. A guest body built with devkitA64: the old split form 62 instructions, 891's 63, 891's
  with this 62. Console (Beautiful Katamari, ABBA against 891's form, four runs): main -1.2 %, job pool -0.8 %, render
  +1.5 %, all threads the same. `REX_ADDR_SHARED_OFF` (compile definition) gives 891's form.
- Port 905: LSFG's menu rows for its flow scale and the generated frame's size, handheld and TV apart (the user: "Give
  an option in the in-game menu to edit the LFSG flow scale, and the resolution of the generated frame for both
  handheld and docked invidually spereately"). "LSFG motion detail" sets `renut_lsfg_flow` (Full 1 / Half 2 / Quarter
  4); "LSFG frame size (handheld)" and "LSFG frame size (TV)" set the new `renut_lsfg_height_handheld` and
  `renut_lsfg_height_docked` (640x360 / 960x540 / 1280x720, and 1920x1080 on the TV; 0, the default, follows
  `renut_lsfg_max_height`, so nothing changes until a player picks a value). Taken when the menu closes, no restart.
  Console: the rows set through the pad, the generator made anew at 960x540 flow 1/2, the values saved and loaded
  again; Ryujinx byte checks at every size and flow, handheld and docked, none different. Menu text in twelve
  languages, not proof-read by native speakers.
- Port 906: game-code batch 8's 27 universal codegen edits as one post-codegen step, `tools/codegen_batch8.py` (the last step that touches
  `app/generated`, after `fixed_ctx.py`; the user: "put them in the base"). Ideas 275 and up were written as text edits of the finished tree and
  screened by the predictor; the 27 kept (stack accesses with a negative displacement off the shared base add, displacement-0 accesses in the plain form,
  loads made of just-stored bytes, store cards at the base page and merged across exits, two stores as one, `fmadds` by float compares, constant shuffles,
  blends, unaligned vector loads, no clamp after the generator's own shift masks, the indirect-call site words and `RexCallTarget`, trail visits in one asm,
  and the branch hints of idea 449, 451, 454 and 456) ran on the console as one build against the same tree without them (Beautiful Katamari): main
  thread -1.4 %, job pool -1.5 %, render thread -2.0 %. Switches: `RENUT_CODEGEN_BATCH8=0` (none), `RENUT_CODEGEN_BATCH8=i310,...` (only these),
  `RENUT_CODEGEN_BATCH8_OFF=i412,...` (these off); with an edit off the output is what the other 26 give. Run on the console-tested tree the tool's
  output is byte for byte what the 27 scripts made of it (3,195 files; `tools/tests/codegen_batch8_test.py`). No source file is edited. A second run on
  the tool's own output changes nothing. `docs/game-code-ideas.md`, "Batch 8".
- Port 907: Project Gotham Racing 4's SDK library natives on Beautiful Katamari, ported by `tools/port_natives.py` (the user: "put pgr4s new library natives in
  katamari"). The tool maps two games' addresses through function pairs that are the same instructions apart from addresses and ports each native with every address
  replaced; it refuses a native whose address does not map, whose function's call closure differs between the games (45: an older XDK callee) or whose function saves
  registers below r1 the native does not write (28). 108 ported (C runtime 19, XGraphics 4, XAudio2 / XMA 85), with their hand.txt and localized.txt lines.
  `tools/localize_native.py`: a copy header's `Calls_` structs are declared before any of them (a struct named one written after it). PC guard: 52 natives
  compared 1.76 M times, no difference. Console A/B 661, three runs: all threads about -0.93 ms a frame (-4.4 %), main about -3.5 % (-0.7, -5.1, -4.6 %). Switches: CMake
  `RENUT_KATAMARI_SDK_NATIVES`, toml `katamari_sdk_natives_off` (a bit a group). The natives library has their rows under Beautiful Katamari.
- Port 908: the run-ahead helper (the redesign table's T14), ON (the user: "I want t14 on by default"): a game's `run` prefetch rules post where their loop is into a ring
  of the thread's own and a helper on core 3 asks for the entries ahead (`rex/runahead.h`, `sdk/src/core/runahead.cpp`, `tools/prefetch_ahead.py`
  kind `run`); CMake `RENUT_RUNAHEAD`, toml `memory_runahead`. Made cheap on the console: 22.4 % -> 3.4 % of core 3 (a 50-microsecond period,
  incremental asks, 12 entries further ahead, rules whose entries are no pointers dropped by the helper itself). Beautiful Katamari's 39
  rules. In-run A/B 660: the whole of T14 (posts and asks) main -2.6 %, the asks alone about -2.4 %; built apart it moved the layout (+0.45 %).
  `docs/memory-predictor.md`, "The run-ahead helper".
- Port 909: the redesign table's T4, OFF: Beautiful Katamari's hand natives can move 16 bytes at a time through a NEON q register
  instead of an inline memcpy (app/src/cpu/hot/banjo_hand_natives.h: detail::B16T<bool>, WithB16; CMake RENUT_HAND_B16_NEON). Off:
  the console did not show it faster (two plain builds +2.5 % and +1.4 % on main, the layout moved; the in-run A/B 662 with CMake
  RENUT_HAND_B16_AB -5.4 % and +0.7 % in two runs of light scenes). Also `tools/runahead_rules.py` (+ `tools/guest_shape.py`): a game's
  T14 `run` rules from the shape of its code, ranked by tools/miss_left.py's waits; the porting and rebasing prompts make them (and the
  prefetch rules) with the predictor.
- Port 906, a fix (pgr3-nx's report, 2026-12-18): idea 310 wrote REX_R1 into the copies but defined it only in the pch's Switch branch,
  so every PC build of a regenerated tree stopped at "use of undeclared identifier 'REX_R1'"; the PC / Mac branch now defines it as the
  plain u32 (the same address; the Switch's code unchanged). tools/tests/codegen_batch8_test.py: test_i310_pc_branch; the equivalence
  check leaves that one line out.
- Port 906, a second fix (pgr3-nx's report, 2026-12-18; a wrong result): idea 359 rewrote two interleaved vec3 loads into nested scopes
  of the same names, so the outer one's REX_VEC3_LOAD read the inner one's address (pgr3-nx's guarded PC run: sub_821F1FB0's copy
  wrote another float; PGR3 10 copies, PGR4 12; Beautiful Katamari 28 of its 98 rewrites, in 13 files, the console-tested build
  included). A stretch that overlaps one rewritten already, or holds a rewrite of an earlier run, stays as it was: 70 rewrites, none
  nested, a second run writes nothing. Tests: test_i359_interleaved_not_nested (fails on the old tool); the equivalence check lets only
  the scripts' nested files differ and finds no nest in the tool's.
- Ports 910-921: The Evil Within's (github.com/BanhMi93P/evil_within-nx dbd9f88a, GPL-3.0) general fixes, audited and hardened
  (the user, 2026-12-18: "port audit and harden from these 3"). On: an OpenFile miss under a writable folder asks the host once
  more (911, the save header made behind the cache), the vertex fetch's lead taken only where readable (913, a whole buffer was
  zeroed), shader loop counts and starts as unsigned bytes (915, as Xenos), setGradientsH / V and register-gradient fetches
  (916; narrowed at the merge to computed-LOD fetches and declared only where used), the generator's kept file times counting
  the included tomls (917). Build settings with the old values: RENUT_FAST_PIPELINES (914), switch_shaders.ps1 -PcBuild (918),
  LIBNX_ROOT (919). Off: the audio threads on the system core (910), XamContentResolve (912), dirty block-rows for compressed
  and mipped textures (920), 5:6:5 textures as the Xenos expands them (921). 915 and 916 change shader text: rebuild a game's
  shader package and DKSH cache after the sync. ultimate-fixes.md rows 910-921.
- Ports 930-944: MUA2-nx's (github.com/FurryLilManChild/MUA2-nx 0.5.0 d16a208d, GPL-3.0) general fixes, audited and hardened. The
  horizon waits file gets ports 727 and 674's rules (930, 931) and an optional semaphore spin (932, off); an output gain with a
  soft limit (933, 1.0 = none), a second game-menu button set (934, empty), the quit-to-main-menu crash fixed (935: the host
  threads paused and the code blocks' swap undone before hbloader takes the NRO back; on, not console-tested here), the build
  stamp from the last code commit (936), a colour resolve read as a 3D LUT written back to guest memory (937, on), 16-bit
  fixed-point targets as FP32 or SNORM (938, 939: off here, on in MUA2's toml), sub-1x variants for the DKSH cache tool (940),
  and four tools (941 member write-backs, 942 the blank-frames dump, off; 943 PNG statistics; 944 RenderDoc textures). Its GPU
  boost, sys-clk and CPU boost left out (no clock changes from peer ports). MUA-nx 0.9 (af589619) brought nothing general (its
  camera, heap lock and update zip are MUA's). ultimate-fixes.md rows 930-944.
- Port 945: MAKO Scaler as banjo_renut_upscale_filter 6 (the game menu's Upscaling row), in three forms on by default (FP16, fast,
  plain, each falling back to the next) with renut_mako_sharpness and the flat test renut_mako_flat (not exact, on at the user's
  word). Port 946: uam patch 19, TEXS.F16 and TLDS.F16 (packed halves straight from samples and texel loads; every other host
  shader byte-identical). Port 947: Beautiful Katamari's SMAA, FXAA and upscale hooked (banjo_renut_composite_after_ps,
  banjo_renut_ui_follow_ps, its built-in settings). ultimate-fixes.md rows 945-947.
- Port 948: MAKO's sharpness in the game menu (a row under Upscaling, 0.0-1.0 in tenths, live, 12 languages). MAKO on the console
  (540p to 720p handheld, ms a pass): FP16 1.50, fast 1.84, plain 2.33 against FSR 1 Full 2.31 and FSR 1 Lite 1.67.
- Port 949: uam checks a pixel shader's colour outputs after register allocation (renut_deko3d_uam_final_check, on): a
  register write after a colour output's final move that lands on its register (the user's report: shaders above 56
  registers, GlobalSink and PressureHoist) fails that compile while the pressure passes are on, and the shader is
  compiled again without them. No shader that was right changes (PGR4, PGR3, Katamari: 900 pixel shaders byte for
  byte); with the passes' guards taken away it brings back all 42 broken ones. tools/tests/uam_final_check_test.py.
- Port 950: Katamari's draw thread, its host code: 35 small exact changes (in-run A/B 700-719 and round 3, 735-749),
  each with its key (on): binding answers kept, refcount and header lines asked for ahead, relaxed refcount pairs, switches
  from lines a draw reads anyway, grouped setter compares, the kernel fast paths' table on one line. Console, standing still
  in the hub: round 3 -2.75 % of the draw thread, 700-719 -0.74 % (render thread unchanged). Rounds 2 and 4 left out
  (slower / flat as a whole; being split). Group A/B targets 695, 697, 699 (gpu/host30_ab.h).
- Ports 951-958 (hydro-thunder-nx 92606f50, 2026-12-16; its base was ours at port 795, so one commit to audit): the automatic front
  buffer made when a game asks for one (951, renut_auto_front_buffer, on: such a game showed nothing), standalone RCAS at the
  scan-out (952, renut_rcas, off), repeated 256-frame PCM blocks soft-muted when the guest's mixer hands the output its last 1024
  frames again and a Switch audio buffer log (953, audio_switch_mute_repeats and audio_switch_buffer_log, off), pacing diagnostics:
  the display's image gaps, a pacing-only report, the made sampler's AF (954; banjo_display_sync_image_gaps on, the rest off or
  logging), the profile / startup-trace / hook-argument tools (955), spirv-cross and uam without .exe on a Linux host (956), the cadence
  hold at the queue for the third refresh at 30 fps (957, street12_present_after_submit, off) and the whole-buffers line's
  stream-overlap count (958). Everything else in the commit is Hydro Thunder's own (XDK 2.0.11164 offsets and hooks, its profile lists,
  its NEON kernels). ultimate-fixes.md rows 951-958 and "hydro-thunder-nx, left out".
- Port 959: Katamari's draw thread, rounds 2 and 4 split in the hub (eight groups, in-run A/B 680-687): kept 682 (724, 726,
  728, 730, 732, 733; -0.5 %) and 685 (753, 758; -0.2 %); left out the 22 others (prefetch hints and switches that came out
  slower or flat) and three refills (the critical section note once a thread, Take in batches, plain clear / resolve items:
  no gain). With port 950 about -4 % of the draw thread standing still in the hub.
- Port 989: LTO builds link again (port 981's relative shader path was not found at an LTO link; smwos-nx's finding).
- Port 988: MasaGratoR's pull request 5 (the profiler's clock and temperature sessions closed again after each report),
  with its missing bracket: GitHub's main did not compile for the Switch from 2026-12-20 until this.
- Ports 985-987, from Space Marine's pull request (BanhMi93P), reworked: the fast pipeline table in .bss (2.39 MB less NRO
  for Katamari); a wider generic shader variant, so a variant missing from the cache compiles in the background instead of
  stopping the frame (renut_deko3d_generic_drops_wide; the cache tool makes the same variants, and an older cache's are used
  first); REX_LOAD_UNALIGNED when tools/vec_unaligned_loads.py did not define it. Their study is
  docs/ultimate-performance-spacemarine-study.md.
- Port 984: the device AddRef hook counts where d3d.h says (it was a fixed 0x3C): a port with another device head
  can no longer have AddRef and Release disagree (Table Tennis's character-select crash).
- Port 978: a fix for a PC hang at a loading screen (Ridge Racer 6, about one run in four): suspend counts on Windows read
  as signed, so a thread resumed while it ran is not left asleep (kernel_suspend_counts_signed).
- Port 979: tools that work for games whose functions keep their names, three base tests fixed, the hot function list
  without the 47 functions that are machine copies now, notes on natives and on tiled games' shader caches.
- Port 980: port_natives.py ports natives between any two games (kernel imports, names, the source's macros).
- Port 981: the Switch shader package builds on any machine (the .incbin path relative to app/).
- Port 982: banjo_cpu_native_off_ranges: machine copies off by address range, one key for an emulator test.
- Port 983: run_ryujinx.ps1 refuses a test toml whose keys sit inside an input table, and turns the prefetch self-test off.
- Port 977: game-code idea 6 is on by default again, with port 976's fixed tool (SSASR_CALL_RELOADS=0 turns it off).
  Katamari's code is as it was before port 975.
- Port 976: idea 6's tool (call_reloads.py) sees every call: named functions get write summaries, and a call of an
  unknown name or a hooked named function may write anything. Katamari's output is unchanged; Nuts & Bolts' wrong
  strtol forwards are gone. Idea 6 stays off until a game's PC self-check shows 0 differences.
- Port 975: game-code idea 6 (tools/call_reloads.py, the reloads after calls) is off by default again
  (SSASR_CALL_RELOADS=1 runs it). It cannot see calls of named generated functions, and gave wrong code in
  Banjo-Kazooie: Nuts & Bolts (4,650 wrong forwards at start-up). Katamari's forwards were right, and go at its
  next code generation.
- Port 974: the machine copies' raw rule ends a vector register's raw pair at a macro that writes the register by name
  (REX_STACK_FWD4, the reload from the frame). Before, a register changed in the frame and reloaded was stored as its
  first bytes: Ridge Racer 6's attract race drew no world on the Switch. `RENUT_RAW_MACRO_WRITES` (on). Copies made
  with the old rule need making afresh; Katamari's are unchanged.
- Port 960: the Switch exception handler commits guest physical memory on its first touch inside the guest window
  too (switch_commit_on_first_touch, on). Before, RexGmQueryProtect's 'found, no access' answer for an uncommitted page
  kept the commit step from running there, and the first touch was fatal on the console (Table Tennis's finding: it
  ended 4 s in; with the fix it played 540 s matches).
- Port 825 fix (SASRT's sync): switch.specs on a build folder with a space in its path; the -T replace took a match the
  space test had overwritten and broke the link. Its test now runs the whole step.
- Port 971: a tall colour-grading LUT strip takes the LUT copy-back of port 937 (spacemarine-nx: Space Marine's 32x32x32 grade is a
  32x1024 strip resolved to 2D and sampled as 3D; port 937 stopped at 64 rows). `spacemarine_renut_lut_tall` (on): width 1..64,
  height 65..1024, only for a destination a 3D fetch was noted over. The peer's own way (a host-side tiling inverse with a GPU wait)
  is not taken. tools/tests/lut_shape_test.cpp.
- Port 972: an alternate-format resolve cache (spacemarine-nx): a resolve destination that changes host format at one address is
  parked, not retired, and taken back when the format comes round (at most 16 textures, 48 MB). `spacemarine_renut_resolve_alt_cache`,
  OFF (not measured alone). tools/tests/alt_resolve_rule_test.cpp.
- Port 973: tools/store_cards.py leaves the card off a D-form store through a register set to r1 on its straight line, and off a
  store through one set to r1 with no constant (spacemarine-nx: 236,534 stack stores plain in its 147 files). The same rule port 74
  had for `ea` stores. `SPACEMARINE_CARDS_DFORM_DERIVED=0`: as before. tools/tests/store_cards_dform_derived_test.py.

## 2026-12-26: what 24 released ports had (ports 988-1281)

From the ports released since 2026-12-19, sorted by area. Forza Horizon and Mafia II are built on another base; their optimisations and
fixes are taken over too. Each port's source, evidence, key and test are in its row of ultimate-fixes.md.

### Kernel, threads and memory

- Switch: a page of game memory the system would not map no longer freezes the console; it is mapped when it is first
  used (990).
- Switch: games keep running with Switch Frame Tap or a cheat tool attached (991).
- Pictures and buffers the kernel functions fill or copy over are noticed by the renderer (992).
- Games that commit one very large block of memory can start: `switch_lazy_commit_min_mb = 32`, and
  `memory_stacks_top_down` for a block over 768 MB (993, 994; off).
- `banjo_system_core = 2` really gives the game core 3 (995).
- A thread's own priority is read back as the game set it (996).
- SignalObjectAndWait cannot miss the answer to its signal any more (997).
- New timing keys, all off, for games that need them: `switch_spin_hint_every`, `switch_smart_nap`,
  `switch_yield_exempt_limit`, `kernel_critsec_max_spin`, `switch_timer_thread_priority`,
  `guest_thread_priority_raise`, `guest_frame_chain_priority` (998-1002).
- A mutex released twice by its last owner no longer frees the next one's (1000).
- Kernel objects used by pointer keep their kind, and are released when the game lets go of them (1003, 1004).
- A call to a small thunk the code generator missed runs instead of stopping the game; look for `[guest thunk]` in the
  log and add the address (1005).
- Unreal Engine 3 games: `thread_self_close_min_age_ms = 20` against a crash when a short-lived thread deletes itself
  (1006; off).

### System, controllers, sound and files

- Saves: a game that writes its save under another name and renames it over the old one works on the Switch; a deleted
  save is really gone, or the log says so.
- The game no longer stops as a whole while a file name is looked up on the SD card; large DLC packages mount much
  faster.
- XamContentCreate, system dialogs and overlapped file reads answer in the order a game expects; long profile settings
  are kept and cut to the reader's size.
- Controllers: only the one in hand rumbles; one that drops out lets go of its buttons after 100 ms; no key repeat
  after a release. New settings: rumble strength, stick outer ring.
- Sound: no tail of the last sound at the start of a new one (XMA); voice banks open without reading every table.
- Title music goes on when a song's file is missing, and a paused or playing song is no longer announced again and
  again.
- A movie that cannot be decoded is shown black and ends, instead of hanging the game.
- The Switch keyboard shows letters for a name field that also takes digits; the player's name (`xam_player_name`) and
  picture (profile.png beside the program) can be the player's own.
- With `guest_network`, sockets work on the Switch, and addresses and ports are right everywhere.
- The log no longer says "No config file" when there is one.

### Game code

- 1035: Fixed machine copies handing over an old register value behind a call with several known targets.
- 1036: Interlocked operations with acquire order can no longer be passed by earlier reads.
- 1037: Games that read a value twice to see another thread's change now really read it twice.
- 1038, 1039: Games with branch thunks and more instruction forms get more of the generated-code savings.
- 1040: Fewer false faults when hand-written natives are checked.
- 1041, 1042, 1043, 1044: Games made of several modules: right calls between modules on the Switch, each module read
  with its own image, PC checks for modules.
- 1045: Post-codegen's analyses take about a third less time.
- 1046, 1047: Code generator: two register values that could be wrong after a call (a saved-register mix-up in
  Katamari's shader compiler code; takes a fresh codegen).
- 1048: The log says so when a build was made with a libnx too old for current firmware.
- 1049 to 1055: Repairs in the profiling, checking and PGO tools.
- 1057: Builds without Renut's renderer link again.
- 1058: Return addresses nothing reads are left out for games that cannot use elide_lr_stores.

### Render targets and resolves

- 1060-1061: The strips of every tiled render target are joined into one resolve and one clear, not every second
  target's, and unrelated headers no longer stop or allow a join.
- 1062: A depth of 1.0 read back as a colour texture is 0xFFFFFF, not 0.
- 1063: Render targets can be made at the size a game uses instead of the size rounded up to whole EDRAM tiles (off;
  for a game's own sizes).
- 1064: The Brightness row works in games that load no gamma ramp and with the game's ramp off.
- 1065: A frame of 1024x720, 960x720 or 1152x720 can be shown as 16:9, as the console shows it (off).
- 1066: A texture that takes resolves of two scales in turn is kept, not made again twice a frame.
- 1067: A CPU read of a resolved texture gets the resolve also when it was left in the render target's image (with
  f3_resolve_lock_readback).
- 1068: Colour-grading strips (512x16, 1024x32) stay at the console's size, so their colours do not bleed at other
  render heights.
- 1069: Shadow maps can follow the 3D's scale above 720 lines (off).
- 1070-1071: Clearing or drawing depth alone covers the whole depth target when a smaller colour target is still
  bound.
- 1072: Dynamic resolution can go straight to its lowest step at a GPU spike (off).
- 1073: Depth bias keeps the console's strength above and below 720 lines.
- 1074: A depth clear also clears the other depth targets that hold the same EDRAM rows.
- 1075: Unread depth resolves of single-sampled targets can be left out (off).
- 1076: With the 32bpp view sync on, a full-screen draw no longer waits for a copy it overwrites.
- 1077: Dynamic resolution can keep to as many heights as it has scale codes, so a step finds its targets (off).
- 1078: Render passes into a texture's smaller mip levels (bloom and luminance pyramids) are kept and read, as on the
  console.

### Drawing

- 1085: The frame capture no longer reads past a draw's saved state.
- 1086: Small pictures the game reads back from the GPU are read at cache speed.
- 1087: Shaders captured in an earlier run are not written again.
- 1088: Games that keep their own vertex declarations draw more of their geometry (Unreal and others).
- 1089: Occlusion queries give the 360's own numbers whatever the resolution.
- 1090-1091: New keys, off, for games whose occlusion answers come too late.
- 1092: Occlusion query batches can be answered in games that use them (a hang before).
- 1093: Query results reach the CPU at once on the Switch (a hang of up to 19 seconds before).
- 1094: A texture that changed only a little is always seen as changed.
- 1095: A texture written in the middle of a frame is right in that frame (missing letters).
- 1096: Less work for index lists sent with each draw.
- 1097: New key, off, for games that reuse an index buffer within a frame.
- 1098: Indices with extra bits and fans with restarts draw as on the 360.
- 1099-1100: Easier ports: device offsets in one place, a helper for texture unbinds inside the game's code.
- 1101-1103: Less work on the render thread (vertex fetch copies, write tracking, long frames).
- 1104: Blending with the blend constant's alpha is right when its colour is used too.
- 1105: New key for tests of the vertex conversion.
- 1106: Games that wait on the vertical-blank callback can run past their first image.
- 1107: Groundwork for games of a very early XDK.
- 1108: Shaders of some later games that were skipped or failed to compile now translate.

### Need for Speed: Most Wanted 2.0

- 1251: The CPU copy of a small resolved texture (a brightness, a colour table) no longer lands on memory the game has
  since freed or reused, which could make a game restart or crash.
- 1252: Games that present through a second texture header over the resolved frame show their picture.
- 1253: Real occlusion queries count only the samples a discarding shader keeps.
- 1254: Lines and points no longer get a depth bias meant for polygons, and back faces use their own.
- 1255: Small resolved textures can reach the game's memory as soon as the GPU has finished them (off).
- 1256: Two switches that send a depth clear again so the GPU's hidden-surface data is valid (off until measured).

### Shaders and the shader cache

- Less stutter in a new area: shaders that draws are waiting to swap in are compiled sooner, a draw no longer waits
  for a shader that differs only in how it reads its vertices, and a new shader is written to the SD card after the
  draw that needs it has gone on. (1132, 1133, 1147)
- Shaders that discard pixels by a whole vector do so by all four components, as the console: projected lights end at
  all their edges. (1139)
- Textures read by whole texel numbers no longer now and then give the texel before. (1141)
- Faster shaders where a game exports from its vertex shaders or nests predicated blocks, and cheaper point sprites.
  (1142, 1143, 1144, 1148)
- A release can bring a pipeline list of its own; the one your console recorded stays. (1138)
- Tools: stand-ins for every shader and pairing, variants of Unreal Engine 3 games, shaders of odd-sized blocks,
  merging a title update's shaders. (1134-1137)

### Showing the frame, frame generation, the menu

- 1110, 1111: docking or undocking the console no longer ends the game with error 2359-0001 on firmware 23.0.1.
- 1112: LSFG works at 360p and 480p with the Quarter flow scale.
- 1113: LSFG leaves the display's interval as it found it, and paces its frames with vsync off.
- 1114: with LSFG on and no shader cache, the game is presented as with LSFG off.
- 1115, 1116: LSFG checks the GPU queue's real scratch size, and ends before the renderer does.
- 1118: with LSFG on the FPS counter shows both the rate on screen and the game's own; the game menu says why LSFG
  does not run.
- 1119, 1120: LSFG's shaders can be made on the Switch from your own Lossless.dll (put it in sdmc:/config/lsfg),
  Lossless Scaling 3.3.0 and later included.
- 1117, 1121, 1122, 1124: options, off: overlay presents outside LSFG, late frames made up for, LSFG's cores, minus
  held for the game menu.

### Forza Horizon

- Frame generation no longer loses 22 MB of memory a minute (1200).
- Shaders: a vertex fetch that shares its index with an earlier one reads the right vertex, and cube maps read in
  loops keep their direction (1201, 1202).
- The shader compiler makes shorter code for switches, one-pass loops, selects and texture sizes, and two faults of
  Mesa's are repaired (1203 to 1209).
- Frame generation is lighter and is on in that form by default: about half of its passes are left out and the
  generated frame is drawn straight to the screen (on the Switch 2.3 ms a real frame instead of 4.9). `renut_lsfg_light = false` brings the whole chain back (1210,
  1211).
- A draw whose alpha test always passes is drawn without it (1212).
- When memory runs out, frame generation pauses and comes back; it no longer ends the game (1213).
- 28 to 32 MB more memory for the game on Switch: the loader's first copy of the code is used again (1214).
- Dynamic resolution leaves room for frame generation (1215).
- Xbox 360 sound: about 183 MB less memory at the start on Switch, no decoder opened for every new sound, less work a
  frame of sound (1216 to 1218).
- Two controllers used as one player: no press is lost to a game that looks at the packet number (1219).
- After an achievement's message the overlay is no longer drawn for nothing (1220).
- Codegen: rules counted from a function's start find their place behind jump tables (1221).
- select(), object references, the Kinect status and core preferences answer as they should (1222).
- The 10 second report shows how idle each core was (1223).
- Dynamic resolution: `renut_dynamic_pixel_share` and `renut_dynamic_frame_aware`, for games whose GPU time does not
  follow the pixels (1224; as before by default).
- The build stops with a name when a codegen step loses an argument of an inlined function (1225).
- The game's country follows the console's language (1226).
- `guest_alertable_zero_sleep_us`: a thread that waits with SleepEx(0, TRUE) can sleep (1227; off).
- One instruction less for each specular light in many games' pixel shaders (1228).
- `renut_deko3d_tiled_passes`: tiled rendering for the large passes alone (1229; off).

### Mafia II

- 1170: Critical sections can be taken without the kernel's hand-over, by name (`kernel_critsec_barging`, empty): the
  cure for a lock convoy. The log names the sections that need it.
- 1171: A thread that only polls one kernel object can wait on it instead (off).
- 1172: A colour resolve into an A8 texture keeps the alpha, as on the 360 (it kept red).
- 1173: A shader's four-tap shadow filter can be read with one gather (off).
- 1174: Copies of resolves that nobody reads can be left out on the GPU (off, until seen on the console).
- 1175: A draw proven to cover its whole target takes the resolved image without a copy, for any vertex shader (on).
- 1177: The render thread is woken once for one sleep; pushes made until it ran woke it again and again.
- 1178: 167 more settings read without a guard's load-acquire in code that runs at every call.
- 1179: Work that writes only the stencil no longer forces a depth resolve to be copied out.
- 1180: Shaders with jumps that change nothing get their loops and branches back instead of the slow form.
- 1181: A pass that only copies a saved picture back can exchange the images instead (off).
- 1182: Listed shaders do the work behind a 0 / 1 mask in a branch (list empty).
- 1183: Vertex declarations a game keeps in its own memory are read when it makes the draw, not when the render thread
  gets there.
- 1184: After a changed hook list only the generated files that really changed are compiled again.
- 1185: A second of the game's waits in the log (`renut_wait_trace_s`), and a critical section's holds by call site.
- 1186: The shader compiler keeps its small blocks in pools of its own: less work in the shared heap, the same
  shaders.
- 1187: Large tiled textures can be untiled by the GPU (off).
- 1188: Listed polling loops of a game sleep on the word they read (list empty).
- 1189: The audio output thread's cores as a key, and a log of the sound's gaps and silences (both off).
- 1190: Half-size targets at full size under dynamic resolution, unused targets kept by frames, a CPU stall on demand
  (all off).
- 1191: GPU callbacks on a thread of their own, for a game that hangs without it (off).

### Max Payne 3

- 1260: A rare crash is gone: a memory access that fails only for a moment is tried again.
- 1261: A thread the system cannot start at once is waited for instead of ending the game.
- 1262, 1263: Games that need the depth of an earlier render target back pay less GPU time for it.
- 1264, 1265, 1269: Less CPU time for textures, video frames and the first frame of a new scene.
- 1266, 1267: The code generator keeps fewer registers alive that nobody reads.
- 1268: Profile-guided builds keep the training of the copied hot functions when the list of copies changes.
- 1270: Square shadow maps can stay at their own size when the scene is scaled (off).
- 1271: Saving asks the SD card less.
- 1272, 1274: Tools for finding a wrong register or a merged function.
- 1273: Destroy knows the resource types of the last XDK (a port's own switch).
- 1275: A game that restarts itself through the homebrew loader can no longer hang on the way out.

### Tools, the generator and the build

- Port 1169: a DKSH cache packed with a raw dictionary can be read by the tools; the GPU ablation measurements work in
  every game.
- Port 1168: tools for porters: functions that break the register convention, another game's addresses left in the
  hooks, a one-step sync,
- missing functions of a game's second module.
- Port 1167: a hanging game can list its blocked threads in the log (`renut_wait_dump_s`), and the CPU guard can tell
  a race from a wrong copy.
- Ports 1165-1166: a test build can keep its shader files in a folder of its own; the Switch's heap can be counted by
  size and class.
- Port 1164: tools/hook_interp.py places the Direct3D hooks that no signature table finds.
- Ports 1161-1163: 142 more hand-written natives in the reference library, from thirteen ports by other people (FMOD,
  PhysX, Wwise, zlib, LZX, LZO, EA audio).
- Port 1160: the shader translator names a file it cannot write.
- Port 1159: frame captures are one file, need 256 MB of free heap, and leave out memory the game never used.
- Port 1158: the build and run scripts work on another PC without edits.
- Port 1157: two profiler settings that could not be set, and three diagnostics that counted wrong.
- Port 1156: a missing game folder is shown in the Switch's error dialog; the program no longer just closes.
- Port 1155: programs without prefetch rules, and emulators, no longer end in the look-ahead's self-test.
- Ports 1153-1154: two instructions' results for NaN, found by the new tests: fctiw / fctiwz as on the console;
  `vmx_cmpb_nan` does what it says (still off).
- Ports 1151-1152: 15,000 instruction tests run on the PC in about a minute.
- Port 1150: the SDK compiles with a libc++ that lacks std::chrono::clock_time_conversion.
- Documents: XDK notes for 2.0.21250, 2.0.9328 with LTCG and 2.0.6995, a table of 14 other ports by XDK, the new
  checks in the three prompts.

### And

- Port 1280: the profiler's log says how many GPU allocations are alive.
- Port 1257: the FPS counter follows within a second, the game menu keeps your language in every game, decimal
  settings have - and + buttons.
- Port 1250: occlusion queries count right at any resolution, also when the picture's targets did not change since the
  last draw.
- Ports 1247-1249, from Need for Speed Most Wanted 2.0: each stick's dead zone and response in the game menu (left and
  right on their own), and
- Switch Frame Tap support (docs/switch-frame-tap.md).
- Ports 1245-1246, also from Need for Speed Most Wanted: a Nuts & Bolts hook no longer sits in other games' builds,
  and the PC build works with an
- older Windows SDK.
- Ports 1241-1244, from Need for Speed Most Wanted 2.0: a setting for games that use thousands of GPU allocations,
  movies with B frames show at
- once, a steadier FPS number in Status Monitor, and a test for functions hooked twice.
- Port 1240: a tool that checks every machine copy writes its results back (kanelynch-nx's wrong return value).
- Port 1281: a game's copy of its depth that nothing reads is no longer made (on since its console test, see 2026-12-27).

## 2026-12-27: after the round

- Late depth resolves are on by default after their console test: a multisampled depth resolve is drawn when it is read, and never when nothing
  reads it (port 1281; Beautiful Katamari's hub: -0.97 ms of GPU a frame, -5.9 %).
- `renut_diag_vs_constants` logs a draw's vertex shader constants, and the draw log shows the alpha test (1282).
- The game's main thread is 2 % faster in Beautiful Katamari: 64 more prefetch rules (port 1284, console).
- The render thread looks ahead at the right lines for small draws: 0.6 % less CPU over all threads (port 1283, console).
- The ball no longer vanishes behind a tree's leaves in the emulator (port 1285; the console always drew it right).
- Stores mark their page after they are done, everywhere: stale vertices or textures by an unlucky thread switch cannot happen any more (port 1286).
- Running the code generator's last steps twice no longer adds prefetches twice (port 1287).
- Loops that reset a flag in thousands of objects skip the ones nobody touched: 3 % less CPU over all threads in Beautiful Katamari, 2 % on its main thread; any game with such loops (port 1288, console).
- A multisampled target cleared twice before it is drawn into again is cleared once: 7 % less GPU time in Beautiful Katamari with 4x MSAA (port 1289, console).
- Multisampled depth copies whose words nobody reads use the shorter shader: 1.2 % less GPU time there (port 1290, console).
- Port 1291: 78 more general edits of the generated game code (batches 9 and 10): 4 % less time on the main thread and 6 % on the thread that draws in Beautiful Katamari's hub (console). `RENUT_CODEGEN_BATCH9=0` leaves them out.
- Port 1292: a page that keeps faulting although it is writable is described fully in the crash report; `switch_transient_fault_repair` (off) also tries to repair it.
- Ports 1300-1322, from PES18-NX v0.98.0 (JohnJames29).
- Port 1300: the game's memory no longer lies where the Switch puts its threads' own pages, which could freeze the console at some starts (`switch_window_avoid_tls`).
- Port 1301: guest memory's backing is freed only once its mapping is really gone.
- Port 1302: the code generator finds its own path on every Windows setup.
- Port 1303: a call to no function names its guest callers in the log.
- Port 1304: draws that can change nothing (no pixel shader, no depth write, no stencil operation) are left out (`renut_inert_no_pixel_shader`).
- Port 1305: a clear of the same EDRAM through another target no longer forces a copy of the last resolve (`renut_clear_takes_handover`).
- Port 1306: passes drawn as one large triangle keep the resolve before them without a copy (`renut_handover_cover_triangle`).
- Port 1307: the edges of an image taken over are drawn, not copied (`renut_handover_edges_drawn`).
- Port 1308: `renut_row_alias_any_rows` (off): the first rows of a taller image sampled without a copy.
- Port 1309: above 1x, the smaller levels of a resolved texture are drawn in place (`renut_resolve_mips_direct`).
- Port 1310: the log says when the command stage gets its core back late (`renut_stage_late_report`).
- Port 1311: `display_sync_margin_ms` (off): a 60 fps cap keeps its images clear of the refresh.
- Port 1312: `input_joycon_sideways_shoulders` (off): SL and SR as LB and RB on a single Joy-Con. A button map that names SL or SR now gets that button alone.
- Port 1313: `switch_thread_priorities_until_read` (none): raised threads that read files give the priority back.
- Ports 1314-1317: more in the logs: what a sound gap or a late frame waited for (`renut_late_frame_waits_ms`), the present's stage times, and a pass's cost by its state (`renut_diag_ps_state`).
- Port 1318: `menu_hidden_rows`: settings left out of the game menu.
- Port 1319: Direct3D's fences start as on the console (`renut_fence_tag_start`); a game that waits for the first one no longer hangs.
- Port 1320: textures a game compresses on the GPU show what it drew (`renut_reinterpreted_resolves`).
- Port 1321: tools/renut_shader_dump.py --scan also looks inside the compressed entries of CRI's CPK archives.
- Port 1322: out-of-date resolve textures are released when GPU memory is short (`renut_release_replaced_resolves`).
- Port 1293: a game that asks what kind an event is (NtQueryEvent) gets the right answer for events the kernel made for it; it was always told "auto reset".
- Port 1294: the guest's printf no longer misreads the letter after %n, and very long number formats no longer write outside their buffer.
- Port 1295: a memory request one page longer than its heap is refused instead of writing past a table
- Port 1296: a very rare fault is mended: when two threads of a game draw in turns and one was stopped at a bad moment, one draw could be lost and another drawn twice
- Port 1297: a full memory card no longer damages the file with the unlocked achievements; the last good one is kept.
- Port 1298: a game that asks whether an event is set no longer disturbs other threads that reset or wait for the same event.
- Port 1340: FSR 3.1's original compute passes, as the reference for the picture and the price of port 1341 (off: `renut_fsr3_original`).
- Port 1342: a temporal upscaler finds the scene, its depth, its camera's motion and the place for its jitter in the draws themselves; most games need to say nothing.
- Port 1343: FSR 3.1 in the menu's Upscaling row, in 12 languages, and Beautiful Katamari's settings for it.
- Port 1344: with FSR 3.1, only the draws that move by themselves are drawn once more for their motion vectors.
- Port 1345: FSR 3.1 keeps its history when dynamic resolution changes the picture's size.
- Port 1346: a diagnostic that writes FSR 3.1's frames to the card one after the other (off: `renut_fsr3_record`).
- Port 1400: the code for playing with the original renderer is kept once instead of in every graphics call.
- Port 1401: a graphics call that sets a state now finds out with one comparison that it may take the short way.
- Port 1402: setting a texture, a vertex or index buffer or one of 42 common states takes about two thirds fewer processor instructions.
- Port 1403: the list that guesses which game data is needed next is followed with less work.
- Port 1404: setting the viewport, the scissor rectangle and the picture that is drawn into takes less than half the instructions.
- Port 1405: counting the users of a texture or buffer takes about 60 % fewer instructions.
- Port 1406: handing work to the graphics queue and ending a frame look for the game's device less often.
- Port 1407: clearing and copying the picture note their changes in one step.
- Port 1408: the calls that read a state back share one table.
- Port 1409: choosing a shader takes about a quarter of the instructions, and the program file holds 270 KB fewer zeros.
- Port 1410: the code that copies a draw's changed state for the render thread no longer carries its seldom cases along (a third of its size)
- Port 1411: a draw's changed constants are compared and copied in one go instead of two
- Port 1412: the usual draw looks at its settings once a frame instead of at every draw
- Port 1413: handing a draw to the render thread takes less than half the instructions
- Port 1414: writing a draw command for the thread that fills the GPU's list takes a quarter fewer instructions
- Port 1415: that thread's loop is half its size and does less for each command
- Port 1416: the render thread takes over a usual draw's changes with about a third of the instructions
- Port 1417: the render thread's main loop is a third of its size; screen clears and copies are queued without memory allocations
- Port 1418: draws whose vertices the game writes itself are captured with a quarter less work
- Port 1419: the game's plain draw calls reach their capture with fewer checks on the way
- Port 1420: the renderer's switches take less room, and after a change of the render resolution a texture drawn at 4x or 6x scale no longer keeps its old texel step (a slightly wrong blur or glow) until the game next changes a texture.
- Port 1421: a repeated draw reads its many settings as single bits of two words; together with port 1422 about a fifth fewer instructions a draw.
- Port 1422: the checks and special cases of a repeated draw stand apart from the usual way, so that less code has to be fetched for each draw.
- Port 1423: finding a draw's textures takes about a third of the code it did.
- Port 1424: finding a mesh drawn before is shorter, its table is searched with the processor's own checksum instruction.
- Port 1425: shader constants are handed over without a detour through a 4 KB buffer.
- Port 1426: checking whether the game changed a mesh, and finding the pipeline for a draw, take fewer steps.
- Port 1427: vertex streams, viewports, render targets and clears are set up with fewer steps a draw.
- Port 1428: log lines and checks no longer stand in the middle of the code for a full draw.
- Port 1429: a repeated draw no longer passes through the code for a full one; vertex conversion takes half the code.
- Port 1430: the check that finds out whether a texture's data in memory has changed, done once a frame for every texture in use, takes fewer steps. It looks at the same data as before.
- Port 1431: what that check needs to know about a texture lies side by side in memory, so the processor fetches it once instead of twice.
- Port 1432: a texture that has not changed is waved through by a very short piece of code; the rest only runs when there is something to do.
- Port 1433: the renderer no longer takes a lock only to learn that no texture was unlocked.
- Port 1434: binding a texture and copying a finished picture into one are shorter in the usual case; the rare cases have code of their own.
- Port 1435: which picture was last copied to a place in memory is looked up in a small flat table instead of a general one.
- Port 1436: the order of a texture's colour channels is read from a small table instead of four chains of decisions.
- Port 1437: a texture used a moment ago is found again without searching, and several loops that were in the program two or three times are in it once.
- Port 1438: texture filter settings are recognised by a single number, and sizes at another internal resolution are worked out without divisions.
- Port 1439: render targets and framebuffers used before are found again in a few steps. New key renut_memo_check, off, for test runs: it compares these remembered answers with a full search while the game runs and writes a line with DIFFERENCE if one is ever wrong.
- Port 1440: handing a recorded draw back for reuse is now one short step; the rare work (batches, refills, frees) is out of its way.
- Port 1441: the renderer's fixed settings are checked with one look instead of two, at hundreds of places a frame.
- Port 1442: with the GPU profile off, its marks at every draw and list cost next to nothing.
- Port 1443: the code that sends a frame's work to the GPU is less than half as long, and helper threads are only woken when they sleep.
- Port 1444: the counters behind the 10-second report cost almost nothing while the report is off.
- Port 1445: showing a finished frame takes about a quarter of the instructions it took; captures, checks and resizes are kept apart.
- Port 1446: settings that can change while playing are read directly, without a function call at every draw.
- Port 1447: about 150 KB of start-up, report and frame generation set-up code no longer stands between the code of every frame.
- Port 1448: the notices and the menu cost nothing in a frame that shows neither.
- Port 1449: the game menu's rows come from tables; 40 KB less code, the same menu.
- Port 1450: recording a draw costs less: one test for all the rare cases, and one mask for what is already bound.
- Port 1451: recording a barrier costs less: all its layouts are read once.
- Port 1452: changing the pipeline, the vertex buffers, the viewport or the scissor costs less.
- Port 1453: a draw with the same textures as the last one costs less.
- Port 1454: changing the render targets and clearing them costs less.
- Port 1455: copies and resolves share their code: a smaller program.
- Port 1456: starting, ending and sending a command list costs less.
- Port 1457: giving memory back after the GPU has used it costs less, and pipelines are made with less code.
- Port 1458: render targets bound again are copied from their first bind, not worked out again.
- Port 1460: the 2,391 system calls the port only logs take 12 bytes each instead of 252 (about 600 KB of the program).
- Port 1461: entering and leaving a critical section that is free takes about half the time; a blocked enter no longer prints a text for the stall watchdog.
- Port 1462: polling a semaphore, releasing one and the kernel's spin locks take fewer instructions.
- Port 1463: waiting on an object, setting an event and finding the host object of a game's own event go straight to the usual case.
- Port 1464: on the Switch a free lock inside events, semaphores and the handle table is taken without a library call.
- Port 1465: the timer thread and waits for several objects sleep on one word instead of a mutex and a condition variable; timers are queued without a lock.
- Port 1466: sending an audio frame and asking for system notifications skip their diagnostics and an unneeded lock.
- Port 1467: the kernel's export table, SHA-256 and the string functions are kept once instead of several times (about 160 KB less code, 90 KB less data).
- Port 1468: file reads, the game file loader, exports and achievements lost code that was never used or stood there several times.
- Port 1469: a Switch build no longer carries the clean-up code of global objects, which never runs there; start-up helpers are smaller.
- Port 1470: the lists of the system's functions are packed when the program is built instead of being put together at every start (about 260 KB less)
- Port 1471: reading the Switch pad takes half the work, in a ninth of the code
- Port 1472: a game's question for the controllers goes to each device once, with a third of the work
- Port 1473: the sound output mixes and converts with less than half the work (its first form hung the console and is mended)
- Port 1474: the game's sound callback and its orders to the sound decoder carry only what they need
- Port 1475: decoded music and voices reach the game's memory in one step, with less than half the work
- Port 1476: a rumble value that has not changed is dealt with at once
- Port 1477: rarely used code for menus, pictures and packages is about 166 KB smaller
- Port 1478: reading game files, movies and Opus music takes fewer steps
- Port 1479: opening a file by its name and asking who is signed in take less work, and the language tables are smaller
- Port 1480: the interpreter for guest thunks exists once, 227 KB less code
- Port 1481: the memory predictor's trail helper needs half the instructions for the same guesses
- Port 1482: the run-ahead helper looks at its rings with a third of the instructions
- Port 1483: small memory blocks are given out and taken back in half the instructions
- Port 1484: the function of a guest callback is found with one load instead of a lock and a search
- Port 1485: the look-aheads' self-test is left out in games without prefetch rules
- Port 1486: a thread that ends no longer keeps up to 230 KB of small memory blocks
- Port 1487: the page tables of the guest's memory take 5 MB instead of 10
- Port 1488: guest memory given back and taken again asks the system once a run of pages, not once a page
- Port 1489: locks and clocks of the C++ library take one step instead of four functions
- Port 1490: on the Switch the settings' definitions are plain data instead of start-up code, and reading a setting is a single load.
- Port 1491: Switch builds without a Vulkan driver no longer carry the Vulkan renderers, which could never start there.
- Port 1492: log lines that are switched off cost less, and the code behind log lines is shared.
- Port 1493: about 1 MB of almost empty tables is no longer stored in the program file.
- Port 1494: the console's movie library no longer carries an H.264 decoder nobody used.
- Port 1495: unused parts of zstd, FFmpeg and the shader compiler are left out, and the built-in shaders take less room; some shaders are compiled once more after the update.
- Port 1496: three bundled libraries (shader translation, logging, menus) are cut down to the parts in use on the Switch.
- Port 1497: the bundled FFmpeg is cut down to what the five sound and movie formats in use need; the decoded output is the same.
- Port 1498: a small reader for command line settings replaces a large library on the Switch.
- Port 1499: reports, menus and start-up lists share one sorting function.
- Port 1500: the stall reports still know the threads of a long session
- Port 1501: the reset guard looks at each object with fewer instructions and makes its plans with one sort
- Port 1502: the input latency stamps lie together, and the sound decoder reads its bits without calls
- Port 1503: the functions for file names and other texts need 32 KB less code
- Port 1504: the gamer picture uses the SDK's picture decoder, 24 KB less code
- Port 1505: folder listings and file handles need 5.7 KB less code
- Port 1506: the self-check at the start no longer makes thousands of texts nobody reads
- Port 1507: allocating game memory and the first write to a watched page run through less code; an interrupt whose function is missing no longer leaves its thread without its own memory
- Port 1508: the stall and CPU reports need 23 KB less code, and the frame boundary 2.4 KB less in every frame's way
- Port 1509: 13 KB less code in functions that run at the start, at the end or in a test
- Port 1530: The stencil part of a depth clear is only sent when something uses the stencil: about 0.2 ms less GPU time a pass at 4x MSAA
- Port 1531: The copy of a multisampled depth buffer for the game's shaders no longer drags a second, unused target along
- Port 1532: A test switch for developers that shows how much GPU time blending costs in scenes that are drawn blended without needing it (off)
- Port 1533: A test switch that counts the full-screen copies a later version could leave out; the check behind it now recognises the games' real copy shaders
- Port 1534: When a game saves the same picture into two textures, both now use the one copy instead of a second being drawn
- Port 1536: Two test switches for developers: a table of what each draw of a frame costs the GPU, and how much of a depth-of-field picture is in focus
- Port 1540: a new diagnostic key, renut_mem_where: what a trip to the Switch's memory costs under each of the GPU's passes, and in which half of the DRAM the game's and the GPU's memory lie.
- Port 1541: In games with more than 128 MB of code, some of the short calls between the game's code and the shared routines could change a register or jump to a wrong place. They are right at any distance now, and a test checks it.
- Port 1550: Functions whose hand-written version is switched off or often steps aside run at full speed again; about half a per cent of the drawing thread's time in Beautiful Katamari's hub (estimate from console samples).
- Port 1551: Calls through function pointers find their target with two instructions less.
- Port 1560: Loops that reset a flag in thousands of objects (port 1288) spend less on finding out which objects nobody touched: fewer page checks, no list compares, and the memory of the objects that do need a look is asked for ahead of time.
- Port 1561: The variables the runtime reads at every draw lie side by side in memory again; the list that says which they are had gone stale, and there are now tools that make and check it.
- Port 1562: After sleeping for the display the render thread fetches what it is about to use in one go, not piece by piece from slow memory.
- Port 1563: After the wait for the display the render thread fetches each frame's meshes, textures and shaders a little before it needs them, in the order the last frame used them.
- Port 1564: The thread that hands the drawing commands to the graphics chip also fetches what it needs in one go after a pause, and a frame's render targets ahead of time.
- Port 1565: What a draw needs to know about its render target lies together in memory.
- Port 1566: The loops of four helper threads had been compiled for small size by mistake after the last round; they are compiled for speed again.
- Port 1567: Two pieces of the game's own code that run every frame were compiled for small size; they are compiled for speed now, and a tool finds others like them.
- Port 1570: the game menu has a Rumble strength row (0 to 100 %) under Rumble; the controller buzzes for a moment at the new strength.
- Port 1571: `renut_smaa_after_last_strip` (off): smoothing waits for the whole picture in games that draw their final picture in strips.
- Port 1572: a crash when a game lets go of one shader twice is mended.
- Port 1573: games start in Ryujinx where they stopped at the first touch of memory not yet there.
- Port 1574: a full SD card or a power cut while the game menu saves no longer costs the settings.
- Port 1575: `renut_declaration_kept_reference` (off): mends a crash in games that hold Direct3D's Release in line.
- Port 1576: the build no longer runs the post-codegen steps twice over one tree.
- Port 1577: clearer reports when a machine copy differs from the original code, and checks for natives in their own file.
- Port 1578: 40 natives from Table Tennis in the library, with the rules for writing natives.
- Port 1579: a test finds variables named as words windows.h defines (they fail only on the PC).
- Port 1510: The helper that fetches memory ahead of the game's loops no longer asks for the same things twice when two loops' places come in turn, and it stops by itself before it takes more than a tenth of its core.
- Port 1511: In levels with many objects the helper now also fetches the objects the game is about to go through; a new tool finds such places in other games.
- Port 1568: The shortened path for ordinary drawing commands from the last round was switched off by a setting it did not need; it is in use now, and the log says so if a setting ever keeps it off.
- Port 1569: The shortened path for the game's small state changes was switched off by a setting it did not need; it is in use now.
- Port 1580: Two new tests make sure that no shortened path is switched off by a default setting again.
- Port 1581: The drawing command after the picture's last full-screen step no longer takes the long way when that step had nothing more to do.
- Port 1582: Games that draw the screen in tiles from recorded commands keep the shortened path for their other drawing commands.
- Port 1299: with a renderer other than Renut's, the game's own SetTexture and SetStreamSource get every argument again.
- Port 1583: Drawing commands with their own vertices need one trip to memory less each.
- Port 1584: The thread that sends drawing commands to the graphics chip no longer fetches its own code ahead; it had cost more than it saved.
- Port 1535: A switch (off) that lets a full-screen copy that would change nothing change places with its target instead of being drawn
- Port 1537: A switch (off) with which the check behind port 1535 also understands copies drawn in several strips
- Port 1539: Two switches that brought nothing on the console are off again, and a test switch now tells why a full-screen copy could not be left out
- Port 1538: A trial switch (off) that draws a depth-of-field blur only in the parts of the picture where it is seen
- Port 1585: Two values every drawing command reads of a shader are stored next to the others it reads.
- Port 1587: The lists of the program's busiest data and code were made again from a measurement of the current build, and now also hold the settings all threads read.
- Port 1543: A test switch that asks the console's GPU whether blending can be left out for opaque pictures without changing a pixel
- Port 1544: Full-screen passes with an alpha test that never drops a pixel are now seen as covering the whole picture
- Port 1588: Allocating and freeing small pieces of memory no longer reads through lists of free pieces that lie in main memory.
- Port 1589: The render thread asks for a mesh's index buffer description earlier, so it no longer waits for it.
- Port 1512: The helper that fetches memory ahead of the game's loops now sleeps longer while the game has nothing for it, which leaves more of the processor free.
- Port 1513: The second helper, which remembers the order in which the game reads its memory, no longer waits for its own notes.
- Port 1514: That second helper now holds itself to less than a tenth of a processor core, also in the busiest levels.
- Port 1515: The game writes a fifth fewer notes for that helper, leaving out those that told it nothing new.
- Port 1545: A picture buffer that is cleared and then painted over completely is no longer cleared first
- Port 1552: the card marks of the hot copies are checked as a whole at the end of the post pass, and a store without one gets it.
- Port 1553: The renderer's built-in comparison takes any test number.
- Port 1590: The renderer's built-in comparison of a setting on and off no longer counts the time its own log takes, so small gains can be told from noise.
- Port 1591: The thread that prepares the drawing commands fetches what it needs to know about a draw's shaders in one go instead of one piece after another.
- Port 1593: The renderer's built-in comparison also shows the time of the game's own main thread.
- Port 1594: The thread that writes the GPU's commands waits less for the data it reads.
- Port 1546: A new option (off for now) lets the last pass of a frame draw straight into the screen's image instead of copying the finished picture there
- Port 1554: The shaders a frame uses are found in the order of the frame before, without a trip to main memory for each.
- Port 1586: Taken back; port 1554 does what it was for.
- Port 1516: 67 more general rules for the recompiled code.
- Port 1548: The trial switch for depth-of-field blurs now also draws the whole blur when a game changes its depth picture by hand in between
- Port 1600: a draw that is the draw before's but for its geometry and constants takes a short way of its own (`renut_steady_draw`, on; A/B 1100): ~430 instructions in place of ~2,200.
- Port 1601: the fast draw has a form of its own for the usual switches (A/B 1101): a fifth fewer instructions and lines of code.
- Port 1621: clearing a render target takes a shorter way: the rare switches are asked once, and what a clear also has to look after is remembered from the frame before.
- Port 1630: Most draws reach the thread that prepares the drawing commands through one shared strip of memory instead of a separate packet each.
- Port 1631: Text and simple shapes the game draws straight from memory reach the drawing thread through one shared strip of memory too.
- Port 1632: Shapes a game hands over directly with their points use the same shared strip of memory.
- Port 1640: the render thread finds a draw's shaders by looking at the shader itself, not in a large table.
- Port 1641: the game's textures, buffers and shaders each start on a cache line of their own, so reading one takes one trip to memory instead of two.
- Port 1642: a draw's vertex layout is found the same way as its shaders (port 1640).
- Port 1650: The thread that writes the GPU's commands sleeps while there is nothing to do, and starts sooner when there is.
- Port 1651: Handing draws from one thread to the next waits less for memory.
- Port 1652: Fences and small jobs reach the render thread without memory allocations or locks.
- Port 1670: a semaphore's word straight from its handle: a poll and a release take one atomic pair in place of three (A/B 1170).
- Port 1671: an event's state in one atomic word: set, reset and wait are one atomic change each (`thread_event_open_word`, on).
- Port 1672: NtSetEvent, KeSetEvent, KeWaitForSingleObject and four more answer straight at the import (A/B 1171).
- Port 1673: the kernel's millisecond tick runs on a small thread of its own, off the game's cores where four are granted (`switch_interval_thread`, on).
- Port 1674: contended critical sections and waits that sleep go by the event's word alone, without a look-up or a reference (A/B 1172).
- Port 1680: the sound output folds and converts a block in one loop, asks for its lines ahead, leaves out silent channels and waits on the device's event.
- Port 1690: Counting the system's calls costs half as much, and nothing where no report is written.
- Port 1691: The frame counters take one look at the clock a frame and copy nothing.
- Port 1602: a steady draw no longer reads the upload ring to ask whether the frame is to be split (A/B 1102).
- Port 1603: a draw that changed something keeps its viewport, shaders' answers, bools and state number where they still stand (A/B 1103); a shader record that goes now always takes the fast draw's kept state with it.
- Port 1610: whether a range of guest memory was written since is asked of two words and one serial instead of a walk over its pages (A/B 1110): 93 to 40 cycles a question.
- Port 1614: a draw's float constants for both shaders go in one short way, and a new command list no longer clears 24 KB that nobody reads (A/B 1114).
- Port 1619: draws whose vertices come with the call have short ways for their geometry and stream (A/B 1118).
- Port 1643: the renderer guesses better which texture or buffer the game uses next when the scene changes from frame to frame.
- Port 1644: setting an index buffer no longer waits for the previous one's data.
- Port 1645: blend settings are stored in fewer steps.
- Port 1647: clears and resolves take less work on the game's drawing thread.
- Port 1648: settings that rarely change are no longer read again at every frame.
- Port 1649: texture filter settings are stored in fewer steps.
- Port 1692: Guest memory is allocated without reading the full part of the heap again.
- Port 1693: Kicks no longer take the callback list's lock.
- Port 1694: Reading the controllers takes no lock for absent players and copies no lists.
- Port 1695: The guest's clock divides by multiplying.
- Port 1696: Frame times that only the log's report prints are not measured in a player's build; the overlay needs no thread of its own.
- Port 1697: The wait trace costs one test a wait when it is off.
- Port 1698: Waking nobody no longer calls the system; waits for one event are shorter; the settings the game reads each frame lie on half the cache lines.
- Port 1611: a draw of a mesh seen before takes a short way of its own, and its buffers are proven unwritten with one question (A/B 1111).
- Port 1612: textures whose kept answer still holds are set in a third of the code, their data asked for one slot ahead (A/B 1112).
- Port 1613: one word a frame says that no texture was rebound, in place of two table lookups for each texture (A/B 1113).
- Port 1615: a mesh's vertex buffers are bound straight from its record (A/B 1115).
- Port 1616: what every draw asks of the shared constants stands on two cache lines instead of about twenty (A/B 1116).
- Port 1617: the texture slots' size answers take a bit each, 8 KB instead of 64.
- Port 1618: the walk for replaced vertex copies, the queued vertex fills and the viewport are only worked on when there is something to do (A/B 1117).
- Port 1646: changing the render target is one straight piece of code (a step towards port 1722; no gain alone).
- Port 1653: A draw's shader constants reach the thread that writes the GPU's commands in one piece instead of several.
- Port 1654: The game's drawing thread waits less for memory when it hands over a draw.
- Port 1655: Recording and playing back the GPU's commands takes fewer instructions.
- Port 1675: a wait on several objects enters and leaves their lists under the locks of its own look (A/B 1173).
- Port 1676: critical sections and spin locks fold the legacy barrier's switch into the word of settings they read anyway.
- Port 1555: Some loops on the worker threads and the main thread fetch their data ahead of time; a new tool finds such loops from a profile of the console.
- Port 1547: Things drawn with a see-through test that nothing in them can fail no longer cost graphics time where they are hidden behind others
- Port 1549: Effects that are switched off, such as a depth-of-field blur at zero strength, no longer make the graphics chip read pictures it does not need
- Port 1622: taking a picture over from the render target at a clear needs a sixth of the code it did.
- Port 1623: the parts of a texture that a resolve touches lie together in memory.
- Port 1624: a resolve remembers the texture it went to in the frame before.
- Port 1625: a picture that is drawn into a texture instead of exchanged with it can no longer leave an older picture on screen for a moment (found by reading the code).
- Port 1626: resolves without rare settings go a shorter way of their own.
- Port 1627: the framebuffer of a pass is found in one step.
- Port 1633: Handing a draw to the drawing thread takes fewer steps and leaves more of the processor's cache to the rest.
- Port 1660: The thread that writes the GPU's commands no longer touches every texture a draw uses to note that it was used.
- Port 1663: Drawing many similar things in a row costs the renderer less.
- Port 1664: Clearing and changing the picture that is drawn into waits less for memory.
- Port 1665: Starting a new list of commands for the GPU is cheaper.
- Port 1666: Handing commands to the GPU asks it fewer questions.
- Port 1667: The renderer finds what it needs of a material in fewer reads of memory.
- Port 1668: Clears send fewer commands.
- Port 1669: Sending constants to the GPU no longer reads memory that is overwritten anyway.
- Port 1682: an audio worker takes the device's requests from one word and sleeps on its wake event alone, where it waited for two objects.
- Port 1677: threads that wait for a semaphore sleep on its own atomic word, and a release wakes them with one change and one call (`thread_semaphore_open_word`, on; A/B 1174).
- Port 1604: a steady draw takes about a quarter fewer instructions of its own (entered before the other draws' tests, what is bound compared as one row, counted by the run).
- Port 1699: Threads wake and wait in fewer steps; the memory report no longer runs (a late frame every 30 s) when no log is written.
- Port 1721: copying a finished picture skips a question that only small ones need.
- Port 1722: changing the render target takes a third fewer steps.
- Port 1634: Copying a finished picture and clearing the screen hand over less to the drawing thread.
- Port 1661: The renderer writes the GPU's most common commands itself, the same ones as before with about half the instructions.
- Port 1662: Switching between materials takes the renderer about two fifths of the instructions it took.
- Port 1681: a short Opus decoder for the usual packet, in front of libopus: half the instructions, the same samples.
- Port 1683: XMA kicks without clocks and sums nobody reads, their marks on one line.
- Port 1730: A trial switch (off) that leaves out invisible blur work now draws it after all when a game asks for the blurred picture later
- Port 1678: a yield reads the counter itself and a sleep goes straight to the kernel, without steady_clock and timespec.
- Port 1760: Text and menus drawn letter by letter reach the GPU as one draw where nothing changes between the letters.
- Port 1761: On the PC a game that follows every refresh no longer runs too fast on a quick display.
- Port 1762: Shaders that read a fourth normal can be translated (a build switch).
- Port 1763: Three switches for games whose saves lose files or do not open a second time.
- Port 1764: The log says what a failed memory request asked for.
- Port 1765: A switch that keeps a game's speed when it cannot keep its frame rate.
- Port 1766: Dynamic resolution can have one target for a game's 60 fps parts and another for its 30 fps parts.
- Port 1767: A switch for games whose smoke and fire cost too much: those are drawn at half the resolution.
- Port 1768: Two obstacles to building on a Linux PC are gone.
- Port 1769: Notes for games of early 2006, and one more thing a port can turn off.
- Port 1770: The log of blocked threads (`renut_wait_dump_s`) works on the Switch.
- Port 1592: Three ways of fetching memory ahead (ports 1560, 1562 and 1563) are off again: two saved nothing on the console; the third (port 1560's) had not been measured then and is on again since it was.
- Port 1605: a composite and a final copy take the fast draw, their hooks behind it (`renut_fast_composite`, A/B 1104).
- Port 1606: a draw that changed only its textures stays a steady one (`renut_steady_textures`, A/B 1105).
- Port 1607: so does a draw with vertices of its own (`renut_steady_up`, A/B 1106).
- Port 1608: a fast draw notes a quarter of what it did for a steady one behind it; the rest is made when one comes (A/B 1100).
- Port 1720: code the game's drawing thread runs only now and then is fetched a little before it is needed.
- Port 1723: setting the viewport takes fewer steps.
- Port 1724: counting the uses of a texture or buffer no longer waits for a list that is only a hint.
- Port 1725: the renderer finds its place again sooner when something new appears in the scene.
- Port 1726: the same for the list of texture and buffer uses, which port 1643 could lose.
- Port 1609: a draw with other shaders asks for its records, spec answers and pipeline ahead and compares fewer lines (A/B 1107).
- Port 1684: Opus sounds kept as 16-bit samples and read in place.
- Port 1685: the XMA decoder reads its coefficients through a window, half the time a frame.
- Port 1686: FFmpeg's FFT pass and half IMDCT four numbers at a time on the Switch.
- Port 1687: an XMA frame's bytes and samples are not copied on their way through the decoder.
- Port 1740: the corners of a frame's covering passes are kept with what their position program read (A/B 1108).
- Port 1556: The sound thread fetches its reverb's data ahead of time; the search that finds such rules no longer skips threads that seldom wait.
- Port 1620: the renderer no longer looks up again which image a game's surface belongs to each time two images change places. Nor each time a game that draws in tiles starts and ends them.
- Port 1656: A draw and the vertex data it reads reach the GPU's command list in one step.
- Port 1657: Less waking of a helper thread in small scenes, and a rare case fixed where the GPU could read data before it was written to memory.
- Port 1658: The thread that writes the GPU's commands spends less time looking for work between two frames.
- Port 1659: Fewer commands and fewer needless wake-ups between the game, the renderer and the graphics driver.
- Port 1635: Text and simple shapes drawn straight from memory take about half the steps on the game's drawing thread.
- Port 1636: Drawing text and simple shapes, and every other draw, makes the game's drawing thread wait less.
- Port 1637: Every draw makes the game's drawing thread wait less for memory.
- Port 1628: the counters and flags that every pass reads lie together in memory.
- Port 1629: a resolve that stays in its target's image is decided in one step.
- Port 1800: no render thread, on by default (renut_direct = false brings it back): the game's drawing thread does the renderer's work at its own Direct3D calls (from mf2_nx's pull request 3 by MasaGratoR).
- Port 1811: In the mode without a drawing thread, each ordinary draw takes about an eighth fewer steps.
- Port 1741: a draw reads two lines of each shader's record, not three and two of its cache entry (A/B 1109).
- Port 1742: what a draw notes of its targets comes from the pipeline key's notes (A/B 1250).
- Port 1743: the render thread no longer asks for a pipeline's lines that only the command stage reads (A/B 1251).
- Port 1744: the fast draw's counts are of the seldom cases; the totals are made once a frame.
- Port 1732: The check that saves graphics time on see-through things (off by default) now remembers its answers, so it should cost the processor far less when it is turned on
- Port 1812: In the mode without a drawing thread, the first draw of each frame copies the game's drawing state once instead of three times.
- Port 1813: In the mode without a drawing thread, clearing the screen and copying a finished picture are done at once, with nothing written down first.
- Port 1557: The tool that finds what to fetch early follows pointers now, and finds loads that wait side by side.
- Port 1558: The renderer's own way of writing the GPU's commands had been switched off by its safety check; what the check found is mended.
- Port 1831: Without a render thread, the game's own calls ask early for the memory the next draw needs.
- Port 1638: Text and sparks made of single quads cost the game's drawing thread much less.
- Port 1734: Movies and other pictures the game paints itself are no longer checked for changes when they are sent to the graphics chip anyway
- Port 1735: A trial switch (off): when a game adds a letter to its font picture, only the changed lines are sent, not the whole picture
- Port 1821: Without a render thread the wait for the display holds no other thread up, and late input works there too.
- Port 1822: Without a render thread a game may suspend its threads at any moment without stopping the renderer.
- Port 1823: Without a render thread the draws are run 32 at a time by the thread that made them.
- Port 1801: When threads other than the render thread draw, a graphics state that was used before is found again in one step.
- Port 1814: Drawing without a drawing thread fetches less from memory for each thing it draws.
- Port 1736: The slow way of sending shader numbers to the graphics chip, used when the fast one is not available, no longer does 1 KB of work for 16 bytes
- Port 1832: The check that a mesh's memory was not changed needs one slow memory read less.
- Port 1639: The game's drawing thread has the memory of its next draw ready before it needs it.
- Port 1341: FSR 3.1 as one more choice of the Upscaling row on the Switch: AMD's temporal upscaler and anti-aliasing in passes of our own, cheaper than the original's and held against them spot by spot.
- Port 1759: a mend in uam: a shader with a return behind a loop lost its end, and the GPU hung.
- Port 1824: Without a render thread clears and resolves wait in the row with the draws.
- Port 1737: Data the system itself writes into the game's memory (decrypted files, network data, sound, copied text) is now seen by the graphics code at once, so it can no longer keep showing an old copy
- Port 1840: The end of a frame costs the game's drawing thread less.
- Port 1825: Without a render thread a held draw is written down without waiting for its own stores.
- Port 1826: Two states of a scene can keep their specialisation answers side by side where they would drive each other out (off: measured, the look costs more than it saves).
- Port 1841: A draw waits less for the memory it reads first.
- Port 1842: Text and menus made of many small pictures are drawn with fewer draw calls again.
- Port 1815: In the mode without a drawing thread, a thing that waits to be drawn is noted down with less work and compared only once.
- Port 1802: The most common way a draw takes runs through less code.
- Port 1738: Three built-in text functions for games with wide (Unicode) text now copy and compare correctly; before, one copied in the wrong direction and one could hang
- Port 1739: A little less work per see-through draw while the alpha test's proof is off (it is off by default)
- Port 1733: The two memory helper threads sleep while the game itself is waiting, instead of looking for work every few microseconds
- Port 1745: Built-in text functions for games that use them now compare, search and cut wide (Unicode) text exactly as the console's own library does
- Port 1804: When threads other than the render thread draw, the next mesh and texture are fetched from memory ahead of time.
- Port 1803: A texture that one draw reads as a 3D texture and the next as a flat one is set up again.
- Port 1805: The check of the fast draws compares every kind of kept answer again, and says how many of each it looked at.
- Port 1846: The two memory helper threads can rest in scenes where the game has time to spare (memory_helpers_busy_pct, off until tried)
- Port 1847: The helper that remembers the order in which the game reads its memory can work in smaller steps; off, because the console found that dearer.
- Port 1848: The helper that runs ahead of the game's loops needs less time for the same work
- Port 1849: The helper that remembers the order in which the game reads its memory can look more often while the game reads (memory_trail_quick_us, off until tried)
- Port 1817: Without a drawing thread the notes for drawing are written into the same small piece of memory again and again.
- Port 1818: Without a drawing thread, handing over a thing to draw no longer makes the processor wait twice.
- Port 1850: The helper that remembers the order in which the game reads its memory now knows the hub too, not only the levels, and a tool makes such lists from recordings of several places
- Port 1851: The same helper can work further ahead of the game when the console runs at a higher clock (off: measured, it cost more than it saved)
- Port 1852: The memory helper now checks the game's object lists half a frame ahead, so the game's main thread can skip that check
- Port 1855: The check of the game's object lists no longer waits for its own notes
- Port 1856: The build says when a rule of the memory predictor lost its place in the generated code
- Port 1853: The memory helper's report says whether it keeps ahead of the game
- Port 1833: The code generator's own lists no longer make it think that every value of a busy function is still needed.
- Port 1834: The PC self-check of the game's code no longer stops checking a function over bytes that are already free.
- Port 1854: tools/profile_lines.py puts a console profile's samples on single instructions and source lines, and compares two builds with the unchanged code as the control.
- Port 1857: The game's main thread waits less for its objects in the levels: their data is asked for a little at a time
- Port 1858: Lists in the game's code ask early for the data they will really read
- Port 1861: Katamari's transform chain, the dearest function of the levels, keeps its matrices in registers: half the instructions, the same results.
- Port 1862: the hand-written functions' exact single load is a third shorter; a zero takes the short way.
- Port 1863: A C++ "is this object a ...?" in the game's code remembers its last answer in place of comparing class names letter by letter.
- Port 1864: FSR 3.1 no longer draws into memory that is not its own; it could stop the whole Switch when a level began.
- Port 1865: The game menu has categories: Graphics, Controls, Game, System, Achievements, each with a list of pages on top. The
  four players, the sticks and the rumble are pages of Controls.
- Port 1866: TAA beside SMAA and FXAA, with rows for how many frames it blends, clearness in motion, ghost removal, flicker,
  sharpness, pixel shift and moving objects. Off unless picked.
- Port 1866: TAA costs the GPU a little more than SMAA: 1.5 ms for the scene in Katamari's hub against 1.3 (its first form cost 2.6 times as much).
- Port 1865: a tab of the menu no longer stays on a page that has lost its rows; TAA's rows are only there where an anti-aliasing row is.
- Port 1867: with TAA every 3D scene of a frame is smoothed over the frames, a portrait or a menu's model over the picture too, each with its own
  history and only where it was drawn; the interface stays as it is.
- Port 1520: the tool that places prefetches can put one at the start of a function, and a test build can time one new prefetch rule against the old one it replaces.
- Port 1521: no change (its prefetch rules were taken back by port 1524).
- Port 1522: no change (its prefetch rules were taken back by port 1524).
- Port 1523: a test build can time prefetch rules in the hand-written functions too.
- Port 1524: Beautiful Katamari's prefetches now reach the data of every object, not of three in four (about 1 % of the game thread expected; not yet measured on the console).
- Port 1870: In the mode without a drawing thread, notes about draws are no longer wiped before they are written.
- Port 1871: In the mode without a drawing thread, a draw takes its two locks in one step.
- Port 1872: Notes about draws are fetched into the fast memory just before they are needed, and changed settings are found with fewer steps.
- Port 1873: Starting and ending each group of draws takes fewer steps.
- Port 1874: Text and menu pieces are copied faster.
- Port 1875: More draws are made in one go, so there are fewer switches between the game and the renderer.
- Port 1876: Fixes a possible freeze when a game pauses one of its threads in the middle of a draw.
- Port 1877: In levels, a new or released texture no longer sends every draw state through the long way once.
- Port 1878: A draw state that was met before is recognised with fewer memory reads.
- Port 1879: A draw with a new texture no longer takes the long way through the texture slots.
- Port 1880: Draws from recorded command buffers and from vertices written on the spot get their constants by the short way.
- Port 1881: The state of the next draw is fetched from memory a draw ahead.
- Port 1884: An image lent for one resolve's draw no longer makes the renderer look all its targets up again.
- Port 1885: Without a render thread a game's kick is done on the spot, and small kicks share one clean of the upload memory.
- Port 1886: The kept copies of vertices and indices are looked through every 240th frame, not every 60th, while there is room.
- Port 1887: A clear or a resolve is written down once, in the place it stays in.
- Port 1888: Clears joined from a tiled target's strips take the short way, and the passes' own code and counts are smaller.
- Port 1889: Without a render thread the code of a pass, a kick and the tiles is asked for in one burst as the game calls them.
- Port 1891: Small draws made one after the other are joined without comparing the whole device state, in levels and menus too.
- Port 1892: The first draw behind a clear, a resolve or a switch of render targets costs the drawing thread less.
- Port 1893: With a resolution below the display's, many more draws take the short way.
- Port 1894: The draw behind an upscale or an antialiasing pass costs the drawing thread less.
- Port 1895: The drawing thread's time no longer depends on where a game's shaders happen to lie in memory.
- Port 1896: A game's own blur and mixing passes cost the drawing thread less.
- Port 1897: The last draws in front of an upscale or an antialiasing pass cost the drawing thread less.
- Port 1900: In heavy scenes the memory helper gives all its time to the thread that gains most from it, usually the game's main thread.
- Port 1901: The memory helper no longer fetches data for places the game only passes through, which makes fewer requests for the same help (no difference in time measured in the hub).
- Port 1902: The helper that fetches objects ahead of the game's loops takes less time for the same work.
- Port 1903: The memory helper follows its thread with less work where many new objects come at once.
- Port 1904: Only a test changed: it no longer fails on a computer that is busy with other work.
- Port 1910: the twenty looks a second for new controllers make their lists only when the console names other controllers than last time.
- Port 1911: a wait that blocks reads its thread's words from one cache line and asks in line what four small functions were called for.
- Port 1912: a game thread's sleep asks its four questions in line, and what it reads lies on one cache line.
- Port 1913: the convoy meter's numbers of a critical section stand on its event's own cache line, so a hand-over moves one line less between cores.
- Port 1914: setting or resetting an event that a wait on several objects has used goes to the event by its word, without the object table.
- Port 1915: the kernel's printf writes runs of letters into one buffer, and a %f without a stream.
- Port 1916: a wait on several objects lets go of its mutexes, lists and slow sections in one loop on one way out.
- Port 1917: an alertable wait or sleep finds its thread's words once, on the thread's own cache line, and calls nothing while no call is queued.
- Port 1920: the program's own shaders, fonts and one lookup picture stand in it compressed: every game's NRO is about 0.8 MB smaller.
- Port 1921: about 24 MB of tables that most games never use are made only when something needs them; the memory they took twice is the game's.
- Port 1922: the settings' descriptions stand in the program compressed and are unpacked when a menu or --help shows one.
- Port 1923: the libraries for sound, movies and packed files no longer bring what nothing here can call: about 0.36 MB off every NRO.
- Port 1924: the shader translator's library no longer brings the shader kinds the Switch's compiler cannot have (92 KB).
- Port 1925: text is formatted by one set of the C library's functions, not by three (about 45 KB).
- Port 1926: the kernel's 2,843 functions that games ask for by number are a list in the program, no longer put together at every start (about 65 KB).
- Port 1927: the H.265 movie player no longer brings the parts of FFmpeg that no movie reaches (130 KB).
- Port 1928: five tables that are nearly all zero no longer take 182 KB of the NRO.
- Port 1929: the shader compiler reads GLSL's words with 17 KB less code; a port without WMV movies can leave out their decoder (CMake RENUT_WMV3_DECODER=OFF), which makes its NRO 357 KB smaller.
- Port 1930: Mirrors, water and passes with volume textures cost less CPU: their draws take the short way that others have since 1801.
- Port 1940: the shader compiler makes GLSL's built-in functions when a shader uses them, not all 303 at the first shader: 4.6 MB less memory in a session that compiles, 37 KB less in every NRO.
- Port 1941: the shader compiler no longer makes a second version of a pixel shader when it can only be the first again (about half of them).
- Port 1942: the shader compiler's front end does not look twice for what it has just not found.
- Port 1950: Mods: files in `mods/<name>` beside the program are used in place of the game's (docs/mods.md). Keys `mods_folder`, `mods_off`.
- Port 1951: The game menu keeps a setting that is at its row's default when the port's built-in settings say something else.
- Port 1952: A log line names games that copy their disc's files to the utility partition (stutter on the Switch); with `stfs_create_device_utility` off the old copies are deleted. Key `stfs_utility_leftovers_remove`.
- Port 1953: Half-size layers (off by default) stay whole once a frame needed too many passes, so fog and smoke do not blink.
- Port 1970: on a PC F2 to F5 and Backtick open the developer's windows only with `developer_windows = true`; the FPS counter is off by default in code too.
- Port 1971: TAA of a portrait or a model over the picture works only on the parts it covers: 0.16 ms less of the Switch's GPU in Katamari's hub.
- Port 1972: a shader in an old DKSH cache whose code never ends (uam before port 1759) is compiled again instead of stopping the GPU; textures that are no render targets no longer search the pool.
- Port 1973: With TAA the motion vectors of a portrait clear only its own part of their target.
- Port 1974: MSAA has a fourth level, 8x: smoother edges than the console's own 4x, for more GPU time. Off by default.
- Port 1975: In the menu's Karla, Cousine and Pixel fonts the French, Polish and Russian letters they lack have the right size, and on a PC they are there.
- Port 1976: TAA finds out how moving things moved without drawing them a second time (up to 36 draws a frame less in Katamari's hub), and more exactly.
- Port 1977: TAA no longer copies its picture back at the end: one pass over the whole screen less.
- Port 1978: and it does so in scenes with a stencil shadow too, whose own use of the stencil stays exact.
- Port 1979: a depth target's stencil is cleared only when something looks at it, also after one resolve that did.
- Port 1980: In the menu a change of resolution, MSAA or frame generation shows at once, not when the menu closes.
- Port 1981: The handheld resolution row goes up to 1600x900 and 1920x1080: the game drawn larger than the screen, and shrunk (supersampling).
- Port 1982: 8x MSAA costs less on the Switch: its samples are averaged by the texture filter.
- Port 1983: The shader predictor finds more of what a game will draw: known shaders with one setting changed.
- Port 1984: The drawing self-check names what differs, and a test that skipped itself runs again.
- Port 1985: The code generator's rules no longer overlook functions that a game's manifest gives a name.
- Port 1986: five rules of the code generator's batch 9 that could leave a wrong value behind are mended (found by running four games' code before and after them); none of it was ever released.
- Port 1987: A game that gives the first page of its memory back twice gets an error, not a crash.
- Port 2000: On the Switch, float constants of a game below the smallest normal number are no longer read as 0 (whole rooms missing in Splatterhouse).
- Port 2001: Overlapped kernel calls cannot be lost, or crash, when the dispatch thread is woken for nothing.
- Port 2002: Lists asked for with XamEnumerate are there at once. Key `xam_enumerate_inline`.
- Port 2003: A depth buffer grown to fit its colour target no longer reads structures the game may have freed.
- Port 2004: With a render thread (`renut_direct = false`): the crash "record worker: unknown command" is gone.
- Port 2005: Fewer shaders compile during play in games whose targets have an exponent bias (make the variant cache again there).
- Port 2006: Frame generation has a Dynamic setting: 60 pictures a second at any frame rate of the game. After a loading screen the first generated picture is no longer a mix of two scenes. Keys `renut_lsfg_mode = 4`, `renut_lsfg_dynamic_max`, `renut_lsfg_dynamic_hold`.
- Port 2007: Shaders that read one texture several times (shadows, blurs) lose the scale arithmetic they never needed. Make the shader package and the variant cache again.
- Port 2008: Games that use the XDK's z pass (BeginZPass, EndZPass) can have it hooked: `sub_BeginZPass`, `sub_EndZPass`.
- Port 2020: No more stripes or an old picture where a game clears a smaller or larger view of a multisampled target (Juiced 2's menu wipe).
- Port 2021: Occlusion queries work for games of XDK 2.0.5632 (`RENUT_D3DQUERY_GETDATA_HOOK_5632`), and the hook checkers see the hook list's own macros.
- Port 2022: Games that write shader constants through D3DDevice_GpuBeginShaderConstantF4 draw with them (`RENUT_GPU_BEGIN_SHADER_CONSTANTS_HOOK`).
- Port 2023: With `f3_resolve_lock_readback`, a lock through any header of a resolved picture's memory reads it, and never over what the CPU has put there since (`renut_resolve_lock_by_memory`).
- Port 2024: A picture put by the CPU where one was resolved is shown, and a resolved picture the game moves in memory stays whole. Keys `renut_rewritten_resolves`, `renut_moved_resolves`.
- Port 2025: `pes13_offscreen_scale` also gives small multisampled targets the shadow maps' scale.
- Port 2026: A full memory no longer ends the game at the next megabyte of draw commands: smaller and spare blocks (`renut_deko3d_command_spares`).
- Port 2027: A build without the in-run A/B (SSASR_NO_AB) compiles again.
- Port 2028: Sound no longer breaks up when memory runs short: the XMA cache keeps 24 MB (`renut_xma_cache_floor_mb`).
- Port 2030: The music thread has a name that the thread keys know ("WMA player").
- Port 2031: Threads that meet at a guest spin lock wait a microsecond before they give the core up (`kernel_spinlock_spin`).
- Port 2040: A crash after a long session in games with lock-free lists (the pop of such a list is one reservation, as on the 360).
- Port 2041: Games that read the pad on a thread with its own clock no longer run slow with the late pad read (`input_late_read_own_clock`).
- Port 2042: Packed 16-bit floats are unpacked and packed four at a time.
- Port 2043: One reciprocal in two costs a quarter less (the second round of Newton is left out where it changes nothing).
- Port 2044: Reciprocal square roots are 20 cycles shorter, as near to the 360's as before (`RENUT_RSQRT_ONE_STEP`).
- Port 2045: The thread that makes the frames can wait at a higher priority, for games that fill the three cores (`renut_wake_priority`, off).
- Port 2046: No more missing letters where a game writes a texture while it is loaded (the emulated GPU).
- Port 2047: A crash report always has its first lines.
- Port 2048: `log_keep_runs`: how many runs' logs stay.
- Port 2049: `bad_call_skip_sites`: calls through a null object that a port has placed can be passed over.
- Port 2050: Idle threads wake a sixth as often.
- Port 2051: The lock functions of XDK 2.0.21250 (two more forms).
- Port 2052: The button that closes the controller applet is not the game's.
- Port 2053: guest_order.txt: `@sync` places a full barrier.
- Port 2054: object_table.cpp compiles on the PC.
- Port 2055: `readback_resolve_filter` and `readback_resolve_log` for the emulated GPU.
- Port 2056: `renut_pcf_gather` also takes a 4 x 4 square of taps.
- Port 2057: tools/pointer_fixpoint.py reads the program that the manifest names.
- Port 2060: a new choice of anti-aliasing, CMAA2 (Intel's; `renut_aa_handheld` / `renut_aa_docked` = "CMAA2", Switch): smooths edges a little better than SMAA and leaves the rest of the picture untouched.
- Port 2061: CMAA2 keeps its textures while the dynamic resolution changes the picture's size.
- Port 2062: `banjo_renut_diag_smaa_compare_s` writes CMAA2's picture before and after as well.
- Port 2063: CMAA2's picture is the one of Intel's own passes, and better than theirs at the picture's border.
- Port 2064: CMAA2's clear and its Z shapes have rows of their own in the GPU table.
- Port 2065: CMAA2 works by compute passes: the same picture for less of the GPU's time.
- Port 2066: a measurement of where the time of CMAA2's edges goes: nearly all of it is reading the picture.
- Port 2067: CMAA2 draws the pixels at corners of edges once instead of twice.
- Port 2068: CMAA2 finds its edges with each pixel read once: the same picture for less of the GPU's time.
- Port 1988: with TAA or FSR 3.1 a game's own count of drawn pixels (occlusion queries) no longer counts moving things twice.
- Port 1997: 900 or 1080 lines in handheld are made smaller by the linear pass, not by an upscaler, and FSR 3.1 as the choice leaves MSAA as it is set there.
- Port 2009: Vertex shaders are 5 to 24 % shorter on the Switch, once the DKSH cache is made again. Keys `renut_deko3d_uam_range_folds`, `renut_deko3d_uam_same_phis`, `renut_deko3d_uam_mask_to_weight`, `renut_deko3d_uam_const_pairs`, `renut_deko3d_uam_shared_exports`.
- Port 2011: On demand a shader skips a light that does not reach the pixel. Keys `renut_deko3d_uam_zero_skip`, `renut_deko3d_uam_zero_skip_fetches` (off).
- Port 2012: One run on the Switch can compare several settings: `renut_diag_bench_cycle` with "set:NAME=VALUE", and `tools/gpu_bench.py`.
- Port 2013: `tools/deko3d_variant_predict.py --pairs`: shader pairings known from elsewhere.
- Port 2014: The log names the program the game was started in place of.
- Port 2010: On demand a pixel shader tests for a discarded pixel first. Key `renut_deko3d_uam_kill_first` (off).
- Port 2070: Games whose own code reads the display's registers no longer get a random value there. Key `gpu_registers_without_gpu`.
- Port 2071: A folder on the SD card that cannot be read (DLC, logs) no longer ends the game.
- Port 2072: Folders in the toml may be given as "sdmc:/folder".
- Port 2073: The crash report is written even when the C library is what crashed.
- Port 2074: A game that waits on no network connection at all no longer hangs on the Switch. Key `net_select_empty_invalid`.
- Port 2075: For ports that install as a title: room for gameplay recording, and the title's own NPDM is left alone.
- Port 1996: 21 more code generation rules: small loads next to each other are read at once, copy loops go in blocks, tiny functions and loops work on locals, runs of interlocked adds take one pair of exclusives.
- Port 1995: TAA no longer writes marks for things that stand still before anything that moves was drawn (no gain measured).
- Port 1989: FSR 3.1's sharpening works two numbers an instruction: a fifth fewer instructions, the same picture.
- Port 1990: FSR 3.1 finds changes of light with a third fewer instructions.
- Port 1991: FSR 3.1's state pass finds the range of colours around a pixel two numbers an instruction, with a third fewer registers.
- Port 1992: Mends in the code generation rules: every changed copy of four more games compiles, and a small function that writes a register in an unusual way stays a call.
- Port 1998: TAA's cheap way of following moving things also works in scenes that draw something between a shadow and its darkening.
- Port 2076: Table Tennis' findings: a counter of what a hand native costs against the generated copy (`tools/native_bench/cycles.py`), and changes a game makes to the screen's state itself are seen where its XDK keeps them.
- Port 2077: 101 small hand-written functions of Beautiful Katamari are out, because the generated code is faster than they are by now: 3 % less CPU time in the hub (console).
- Port 2078: The game menu has two pages fewer: upscaling is on the resolution's page ("Resolution and upscaling"), and System is one page. A tab with one page has no list on top.
- Port 2079: The Switch build fixes the on/off keys of every hand-written function, however many a game has and whatever its list is called; before, games with a list of their own (Table Tennis, Project Gotham Racing 3) still asked at every call.
- Port 2080: `tools/native_bench/cycles.py` no longer calls two programs' results different because of its own call table (Table Tennis).

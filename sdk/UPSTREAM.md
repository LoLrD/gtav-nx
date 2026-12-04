# Origin of this SDK

Copied from the `sdk/` folder of [masseffect-nx](https://github.com/nebadasSwifty/masseffect-nx) at commit
`650e14ef109fb0d39bd68ba8d7af61fe459265b8` (2026-10-09): a fork of the [ReXGlue SDK](https://github.com/rexglue/rexglue-sdk)
v0.10.0 (commit `c94f5ebdcb3c9d1a460ca48e04f9758448f8d518`) with the Horizon (Nintendo Switch) layer by StevensND and the
code generator and runtime changes of masseffect-nx. The third-party sources are fetched with `tools/fetch_thirdparty.py`.

## Local changes

- `cmake/rexglue_helpers.cmake` (`rexglue_configure_target`, desktop branch): add imgui's include path to the title
  target. The fork links imgui privately into rexruntime and fixed the include path only in
  `cmake/rexglue_switch.cmake`; `rex_app.cpp` and `rex/ui/style.h` include `imgui.h`, so desktop builds failed.
- `cmake/rexglue_helpers.cmake` (`_rexglue_stage_macos_vulkan_runtime`): locate `MoltenVK_icd.json` next to the
  helper file instead of `${REXGLUE_ROOT}/cmake`. `REXGLUE_ROOT` is a directory-scoped variable of the SDK, empty in
  the title's directory where the post-build copy is configured, so macOS links failed copying `/cmake/MoltenVK_icd.json`.
- `src/kernel/xam/xam_ui.cpp` (`XamShowKeyboardUI`): cvar `keyboard_ui_auto_text`. When set, keyboard prompts are
  answered with that text at once, without the ImGui dialog, so automated runs can pass name entry (NieR asks for the
  hero's name after the difficulty menu; `headless` answers with the empty default text).
- `src/graphics/pipeline/shader/spirv_translator.cpp`: `var_main_tfetch_lod_` was assigned the int variable
  `xe_var_vfetch_bound` (a broken merge of the fork's vfetch bound tracking: `var_main_tfetch_lod_ = var_main_vfetch_bound_ =
  createVariable(int ...)`, with the float `xe_var_tfetch_lod` created and dropped). Every pixel shader with a texture
  LOD bias then did `OpFAdd(int, float)`: invalid SPIR-V that MoltenVK rejects ("no matching function for call to
  spvFAdd"), and the failed pipelines led to a crash in MoltenVK's descriptor update on the GPU command thread (NieR
  froze on the first loading screen). Each variable now has its own declaration, as in upstream ReXGlue.
- `src/system/xam/content_manager.cpp` (`ListContent`): the result of `ReadContentHeaderFile` (an `X_RESULT`, Win32
  codes: `X_ERROR_FILE_NOT_FOUND` is 2) was tested with `XFAILED`/`XSUCCEEDED`, which check NTSTATUS severity bits, so a
  missing `.header` counted as success and the game got an uninitialized entry (NieR's 15 Nightmares DLC listed as
  `'@0p'`; save folders without a header the same). Now compared with `X_ERROR_SUCCESS`.
- `include/rex/kernel/xboxkrnl/video.h`, `src/kernel/xboxkrnl/xboxkrnl_video.cpp`: `GuestSwapCount()`, the number of
  `VdSwap` calls (one per guest frame), so a title can feed the F3 debug overlay's FPS line
  (`ReXApp::SetGuestFrameStats`); the SDK had no public frame counter.
- `src/graphics/vulkan/command_processor.cpp`: run-time GPU debugging cvars for bisecting wrong images —
  `gpu_debug_skip_draw_first`/`gpu_debug_skip_draw_count` (skip draws by index within a frame), `gpu_debug_skip_ps`
  (skip draws by pixel shader hash), `gpu_debug_describe_draw`/`gpu_debug_describe_frame` (log shaders, primitive, render
  target, blend and resolve registers of one draw or a whole frame). All off by default.
- `thirdparty/FFmpeg/config.h`: select `config_switch_aarch64.h` for `__SWITCH__`. masseffect-nx ships that header and
  un-ignores a modified `config.h` in its `.gitignore`, but the modified `config.h` is not in its repository, so a Switch
  build of the published tree fails with `#error "no config"`. The WMV3 add-on (`config_masseffect_wmv3.h`) is not
  included: NieR has no WMV movies.
- `src/kernel/xam/xam_ui.cpp` (`XamShowKeyboardUI`, Switch only): show the system software keyboard (libnx `swkbd`)
  with the game's title, description and default text instead of the ImGui keyboard dialog, which has no usable input on
  the console. `keyboard_ui_auto_text` and `headless` still take precedence.
- `src/ui/switch_perf.cpp`, `src/graphics/vulkan/render_target_cache.cpp`: the GPU A/B lap (L+R+ZL) splits transfers
  into stencil bit draws (64) and host depth stores (128), and resolves into render target dumps (256), clears (512)
  and copies (1024); the old "no transfers" (2) and "no resolves" (4) modes still cover all of them. "No draw
  pixels" (2048) gives the guest draws a zero scissor, so the GPU still runs their vertices but shades no pixel.
- `src/graphics/vulkan/render_target_cache.cpp`, `command_processor.cpp`: `gpu_debug_describe_frame` also logs EDRAM
  ownership transfers (`[transfer]`, with the 8 stencil bit draws of a depth destination when the device has no
  `VK_EXT_shader_stencil_export`) and render target dumps for resolves (`[dump]`).
- `include/rex/graphics/vulkan/edram_dump_records.h`, `render_target_cache.cpp`: a resolve does not dump a render target
  again if the same rectangle of it was already dumped to the EDRAM buffer for the same resolve span and nothing has
  changed since (any draw, transfer, resolve clear or cache clear forgets the records; a dump drops the records of the
  EDRAM range it overwrites). NieR resolves the same 640x360 4xMSAA target three times in a row in the menu.
- `src/graphics/vulkan/render_target_cache.cpp`: the generated render target dump and EDRAM transfer shaders compute
  EDRAM addresses without 32-bit integer multiplies and divisions. NAK emits the microcoded legacy `IMUL` on Maxwell
  (SM50, the Switch's GM20B), and a dump or transfer pass of a 640x360 4xMSAA target cost 8-10 ms there. Multiplies by
  constants are sums of shifts, products with the pitch are float products (exact below 2^24), and divisions by a
  constant tile size or the pitch are `uint((float(x) + 0.5) * (1 / d))`, exact for x < 2^16 even with a reciprocal
  off by 2 ulp.
- `readback_resolve_max_kb` (`src/graphics/command_processor.cpp`, Vulkan path): reads back only resolves up to that
  size; `gpu_debug_describe_frame` logs every readback (`[readback]`). With `readback_resolve = "fast"` every resolve
  was copied back to guest memory: in NieR's gameplay 28 per frame, about 56 MB, all `memcpy` on the GPU command thread
  (plus the cache invalidation of the readback buffer and the texture reloads the CPU writes cause). NieR only reads
  its exposure chain (4-256 KB); `readback_resolve_max_kb = 256` keeps the image right.
- `src/graphics/CMakeLists.txt`: on Apple the `rexgpu-xenos` dylib keeps default symbol visibility, so an app can link
  it (NieR's native renderer uses the SDK's shader translator and register file); the plugin loader still opens the
  same image. Other platforms keep hidden visibility; the Switch build is a static archive.
- `include/rex/ui/vulkan/functions/device_1_0.inc`: the device function table also loads `vkCmdBlitImage`,
  `vkCmdClearDepthStencilImage`, `vkFreeDescriptorSets`, `vkCmdWriteTimestamp`, `vkGetQueryPoolResults` and
  `vkCmdCopyImage` (core 1.0), used by NieR's native renderer for resolves, new depth targets, evicted resolve images,
  GPU time per category and EDRAM tile transfers between render targets.
- `src/ui/vulkan/vulkan_presenter.cpp`: guest output images also have `VK_IMAGE_USAGE_TRANSFER_DST_BIT`, so a graphics system
  can blit or clear its frontbuffer into them (NieR's native renderer).
- `include/rex/ui/graphics_upload_buffer_pool.h`, `src/ui/graphics_upload_buffer_pool.cpp`: a pool reports how many pages
  it holds and their size (`page_count`, `page_size`), for NieR's native renderer memory report.
- `include/rex/ui/vulkan/upload_buffer_pool.h`, `src/ui/vulkan/vulkan_upload_buffer_pool.cpp`: an upload buffer pool can
  ask for host-cached memory (flushed explicitly when not coherent). On the Switch, CPU writes to the uncached
  upload memory NVK exposes ran at ~100-180 MB/s in NieR's native renderer.
- `src/ui/switch_perf.cpp`: `RexSwitchPerfUseModes(masks, names, count)` replaces the A/B lap's mode table (up to 16
  modes), so a graphics system with its own skip bits (NieR's native renderer) gets a short lap of its own modes.
- `include/rex/graphics/pipeline/shader/spirv_translator.h`, `src/graphics/pipeline/shader/spirv_translator_fetch.cpp`:
  the pixel shader modification has an `implicit_lod` bit. With it, texture fetches whose LOD comes from implicit
  gradients sample with implicit LOD and the fetch's LOD as a bias, instead of coarse derivatives scaled by `exp2(lod)`
  passed as explicit gradients (on Maxwell explicit gradients compile to the slower TXD). Fetches with register
  gradients stay explicit. NieR's native renderer sets it unless its A/B lap is in the "explicit gradients" mode.
- `include/rex/ui/vulkan/device.h`, `include/rex/ui/vulkan/functions/device_khr_pipeline_executable_properties.inc`,
  `src/ui/vulkan/vulkan_device.cpp`: cvar `vulkan_pipeline_statistics` enables `VK_KHR_pipeline_executable_properties`
  (feature `pipelineExecutableInfo` and its three functions), so NieR's native renderer can log the compiler statistics
  of each pipeline and collect NVK's NAK assembly on the console.
- `include/rex/ui/vulkan/functions/device_1_0.inc`: `vkCreatePipelineCache`, `vkDestroyPipelineCache` and
  `vkGetPipelineCacheData`, for the native renderer's pipeline cache kept on disk between runs.
- `include/rex/graphics/pipeline/shader/spirv_translator.h`, `src/graphics/pipeline/shader/spirv_translator.cpp`: the
  pixel shader modification has `position_shift`. NieR's native renderer draws the shadow map and the shadow mask at a
  reduced resolution; PsParamGen positions of such draws are multiplied by `2^position_shift` back to guest pixels.
- `include/rex/filesystem/read_filter.h`, `src/filesystem/read_filter.cpp`, `src/system/xfile.cpp`: a read filter.
  After a successful guest read, `XFile::ReadInternal` passes the file's entry, offset and the bytes read to the filter
  set with `rex::filesystem::SetReadFilter`. NieR uses it to show Switch button icons and texts without changing the
  game files.
- `include/rex/filesystem/read_filter.h`, `src/filesystem/read_filter.cpp`, `src/system/xfile.cpp`,
  `src/kernel/xboxkrnl/xboxkrnl_io.cpp`, `src/kernel/xboxkrnl/xboxkrnl_io_info.cpp`: a file can grow past its end
  without changing it on disk. `SetReadExtension` is asked after every guest read (also one that hit the end of the
  file) and may fill the rest of the buffer, returning the new byte count; `SetSizeExtension` adds bytes to the size
  that `NtQueryFullAttributesFile` and `NtQueryInformationFile(FileNetworkOpenInformation)` report
  (`ReportedSize`). GTA V uses it to place a restyled Scaleform movie after the end of an archive.
- `src/codegen/codegen_writer.cpp`, `src/codegen/args_in_registers.cpp` (`FindUninitializedLocalReads`): after
  emitting, every body is checked for register locals (r0-r31, f0-f31, cr0-cr7, ctr) read before any write on every
  path from its entry. Such a function continues another one (a tail stub split off by the manifest, an entry in the
  middle of a function, a setjmp-like save) and would read zeros from its zero-initialized locals. It takes those
  registers from ctx at entry (`FunctionNode::liveIn`) and every direct caller stores its copies to ctx before the call,
  without taking anything back; a function that reads a scratch register (r0, r2, r11, r12, f0) is marked
  `share_registers` instead (the stack probe). It and its callers are emitted again. Inline saves of callee-saved
  registers, `mfcr` and the caller-side stores do not count as reads. Vector registers are only counted (379 functions
  read one they never write, mostly the source of a `vrlimi128`; they keep reading zero). `mflr` under `skip_lr`
  writes 0 to its register.
- `fast_vmx_estimates` (`include/rex/ppc/intrinsics.h`, `src/codegen/builders/vector.cpp`): `vrefp` / `vrsqrtefp` as the
  ARM estimate plus one Newton-Raphson step (~2^-16 relative, the PPC guarantees 2^-12); the reciprocal square root
  keeps the estimate's +-0 -> +-inf and +inf -> +0 (the step would make 0 * inf).
- `single_float_ops` (`src/codegen/function_graph.cpp`, `src/codegen/builders/floating_point.cpp`): a per-function
  dataflow marks FPRs that hold single values (lfs, single arithmetic, frsp, moves and sign ops of those; the entry and
  double results clear them, a call clears f0-f13, or every FPR when the function keeps callee-saved registers in ctx).
  With single inputs `fadds` / `fsubs` / `fmuls` / `fdivs` / `fsqrts` compute in float (bit-identical: double rounding
  is innocuous for them) and `fmadds` / `fmsubs` / `fnmadds` / `fnmsubs` are one `fmaf` (one rounding to single, as on
  the Xenon). `fp_forms_verify` (validation builds) computes both forms at every converted instruction, keeps the old
  value and counts input / result differences (`rex_fp_check` in the pch).
- Plain guest memory (`REX_PLAIN_GUEST_MEMORY`, ported from the NieR SDK): `REX_LOAD_*` / `REX_STORE_*` drop `volatile`
  and the code generator emits `REX_LOOP_BARRIER()` at every loop head (target of a backward branch or jump-table entry),
  so polling loops still re-read memory. MMIO stays volatile; the generated code needs `-fno-strict-aliasing` (CMake
  option `GTAV_PLAIN_GUEST_MEMORY`). The
  AArch64 FPCR accessors clobber memory, so guest loads cannot move across a rounding-mode change.
- Indirect call promotion (`indirect_profile`, `indirect_promotions_file`, `indirect_promotions_verify` in the
  manifest; `src/codegen/builders/control_flow.cpp`, `src/system/indirect_dispatch.cpp`,
  `resources/templates/codegen/_indirect_call.inja`): a profile build counts guest call site -> target pairs
  (`REX_INDIRECT_PROFILE`, cvar `indirect_profile_file`); the listed `bctrl` / tail `bctr` sites then call their one or
  two dominant targets directly behind a compare of the target (`if (ctr != T) goto miss; sub_T(ctx, base);`), so the
  arguments-in-registers pass sees an ordinary direct call. Any other target takes the dispatch table as before. The
  verify option checks every guarded call against the table (`indirect promotion DIFFERENCE`).
- `CMakeLists.txt`: the output directory of the libraries and tools is `REXGLUE_OUTPUT_DIR` when the including
  project sets it, `out/<platform>` otherwise. A Switch title sets it to its own build directory, so its normal,
  profile-generating and profile-using builds no longer overwrite each other's libraries in the shared
  `out/switch-arm64` and the SDK can be built with the title's PGO flags.
- `src/kernel/xboxkrnl/xboxkrnl_xconfig.cpp` (`XCONFIG_USER_LANGUAGE`), `src/kernel/xam/xam_locale.cpp`
  (`XamGetLanguage`): answer with `rex::UserLanguage()`, the `user_language` cvar when it is set and the system
  language otherwise. XConfig returned the cvar as it is, 0 by default, and a game that reads the language through its
  own static `XGetLanguage` (GTA V) took 0 for an unknown language and fell back to English; `XamGetLanguage` was a
  stub that returned 0.
- `src/input/switch/switch_input_driver.cpp`, `include/rex/input/switch/switch_input_driver.h`: gyro aiming on pad 1
  (cvars `input_gyro*`). The motion sensor of the right hand (the console in handheld, the Pro Controller, the right
  Joy-Con of a pair) is read every poll, its new samples averaged; the yaw is the turn around the up direction measured
  by the accelerometer, so it does not depend on how the device is held, and the pitch the turn around the device's
  left-right axis. Both become right stick deflection on top of the physical stick, past a tremor deadzone and with the
  game's stick deadzone jumped. The title says when the game aims and when it is paused (`SetGyroAiming`,
  `SetGyroPaused`); by default the gyro works only while aiming.
- `src/core/threading_switch.cpp`, `src/ui/switch_perf.cpp`, `src/system/xthread.cpp`: the fourth core. When the
  launcher's NPDM gives the process cores 0-3 (the NSP forwarder of `tools/switch/build_forwarder.sh`), every new
  thread is put back on cores 0-2 at the start of its body (`ThreadStartRoutine`; libnx's pthread layer gives a new
  thread all the process's cores after `threadCreate`), and only the guest threads listed in
  `switch_guest_core3_threads` widen their own mask to 0-3 when they start. The system shares core 3 (another port
  measured about a third of it left for the game, and real-time audio there dropped out), so it takes throughput work
  such as the game's job workers, never the audio or the threads on the frame's critical path. With three cores
  (a launch from the Homebrew menu) nothing changes. `switch_core3_listed_only = false` leaves every thread on the four
  cores, as libnx creates them. The ideal core passed is -1: libnx creates threads with "any core", and with that
  ideal core Horizon refuses -3 (keep the ideal core) as an invalid combination.
- `src/system/xam/user_profile.cpp`, `src/core/system_user.cpp`, `include/rex/system_user.h`: the profile's name
  (`XamUserGetName`, `XamUserGetSigninInfo`) is the nickname of the console user (the user picked at launch, else the
  last one who opened a game), cut to the 15 bytes of an Xbox gamertag without splitting a UTF-8 character; "User"
  when there is none or on other platforms.
- `src/kernel/xboxkrnl/xboxkrnl_audio_xma.cpp`, `include/rex/audio/xma/context.h`: `XMASetLoopData` reads the caller's
  12-byte `XMA_LOOP_DATA` (start, end, count, subframes), not a whole 64-byte context, and writes only the context's
  loop fields, each word with one atomic update so the decoder's writes to the same words are kept (port 463 of
  renut_nx_ultimate_base, from Ridge Racer 6 Recomp; there looping music got a loop count of 0).
- `include/rex/audio/conversion.h`: the 5.1-to-stereo fold reads a NaN or infinite channel sample as silence, so one
  bad voice no longer turns both speakers into NaN until the next frame (ports 399/457 of renut_nx_ultimate_base).
- `src/system/xthread.cpp`, `src/core/threading_switch.{h,cpp}`: `switch_audio_core3` (off) runs the Audio Worker and
  the XMA Decoder on core 3 only when the process has it, for a console A/B against Theft4-NX's measurement (GTA IV on
  this base: 5-7% of a frame).
- `src/codegen/builders/vector.cpp`, `include/rex/ppc/context.h`: `vmaddfp` (and its VMX128 forms) and `vnmsubfp` are
  emitted as one fused multiply-add (`simde_mm_fmadd_ps`, `vfmaq_f32` on AArch64), rounded once as on Xenon, instead of
  a multiply and an add that only fused while the compiler contracted floating point.
- `src/ui/switch_libc.c`: `_sbrk_r` replaces libsysbase's weak one with the same moves under malloc's recursive lock
  (renut_nx_ultimate_base port 270, from Blur and SASRT). libsysbase's moves the break with a plain load and store,
  `sbrk(0)` included, and plume reads the heap's room with `sbrk(0)` from its own threads: a read just before malloc
  moves the break and the store after it undoes the move, and malloc fails with the heap's room untouched
  (`std::bad_alloc` on the console). Past the end it first asks plume's GPU region for its free bottom
  (`plume_region_give_back_for_sbrk`, which our plume already had with no caller).
- `src/system/xmutant.cpp`: a release of a mutant whose handle is published before Initialize creates its native
  mutant returns X_STATUS_MUTANT_NOT_OWNED instead of calling through null (renut_nx_ultimate_base port 110).
- `src/kernel/xam/xam_info.cpp`: `XamLoaderLaunchTitle` keeps the joined launch path in a string; a string_view
  pointed at the freed temporary (renut_nx_ultimate_base port 497).
- `src/filesystem/devices/stfs_container_device.cpp`: a file or directory-table chain that reaches a block
  without a hash entry ends there with an error instead of reading through null (port 505, a damaged package).
- `src/kernel/xam/xam_content.cpp`: the deferred XamContentCreate work holds its own copy of the root name, not a
  view of guest memory the game may reuse before it runs (port 292).
- `src/system/xfile.cpp`: after a read the position is the read's offset plus the bytes read, a read at offset 0
  included (it was added to the old position; port 312).
- `src/system/kernel_state.cpp`: an overlapped completion writes the extended error and the length, then a
  release fence, then the result the game polls (port 312).
- `src/system/xam/content_manager.cpp`: existence checks and folder creation use error codes, so an SD error is
  a failed save instead of an exception; the thumbnail is not written through a null file (port 313).
- `include/rex/system/xam/user_profile.h`, `src/system/xam/user_profile.cpp`: settings have a virtual
  destructor, the settings map is locked, and a setting file that cannot be sized or written is logged instead of
  crashing (ports 159 and 358).
- `src/core/timer_queue.cpp`: a recurring timer more than a second late (the console slept, the process was suspended)
  goes on from now instead of firing once for every interval it missed (renut_nx_ultimate_base, from katamari-nx:
  after a 6.5-hour sleep that replay held 66-88% of a core for minutes). Test test_timer_skips_missed_intervals.
- `src/core/clock.cpp`: `clock_nap_clamp` (on): a gap of more than 250 ms in which no thread read the guest clock
  (the console asleep or at HOME) is cut to 250 ms of guest time, so the game does not see the whole nap as one frame
  (renut_nx_ultimate_base port 57, from ds3-nx: Dead Space 2's audio crashed within seconds of waking). Test
  test_clock_cuts_a_nap.
- `src/input/switch/switch_input_driver.cpp`: `input_switch_disconnect_grace_ms` (1000): a controller HID reports
  absent is kept, with its last state, until it has been gone that long, so a Bluetooth hiccup does not reach the game
  as a disconnect (GTA V's "controller disconnected" pause); a controller connecting meanwhile ends it at once
  (renut_nx_ultimate_base port 52, from sasrt-nx).
- `src/system/xam/content_manager.cpp`, `src/kernel/xam/xam_content.cpp`: a save the game writes again
  (XamContentCreate's CREATE_ALWAYS / TRUNCATE_EXISTING) is moved aside to `<xuid>/<title>/Rewriting/<type>/<name>`
  instead of being deleted, and dropped when the game closes the new one; if the game never closed it (a crash while
  saving), the save before it is put back at the next look (listing, existence check, open). Before, a crash mid-save
  left an empty save (renut_nx_ultimate_base port 330, from blur-nx 1.0.2). Test test_save_set_aside_until_closed.
- `src/ui/switch_perf.cpp`: a refused `nvMapCreate` or GPU `MapBufferEx` is retried for up to 10 s with pauses of
  1 to 250 ms (it was three tries over 26 ms); deko3d aborts on such a failure, so a long wait beats a crash
  (renut_nx_ultimate_base port 282: Blur's 2359-0001 at load, 1 start in 19).
- `src/kernel/xam/apps/xam_app.cpp`: the content enumeration message writes its item count on NO_MORE_FILES too (0),
  so a caller never reads a stale count and enumerates forever (rexglue-sdk PR 496).
- `src/kernel/xam/xam_task.cpp`: XamTaskSchedule releases the handle Create() took (the guest only gets a dummy
  handle), so each task thread no longer leaks with its guest stack (rexglue-sdk PR 496).
- `src/system/xobject.cpp`, `src/kernel/xboxkrnl/xboxkrnl_ob.cpp`: CreateNative stores the handle in the object header
  and ObDereferenceObject looks it up there first, so dereferencing an enumerator (no dispatch header) no longer
  releases whatever object its body happened to name (rexglue-sdk PR 496).
- `src/kernel/xboxkrnl/xboxkrnl_threading.cpp`: NtReleaseSemaphore writes the previous count only on success, and
  NtCancelTimer writes its BOOLEAN state as one byte instead of a u32 that overwrote three bytes after it
  (rexglue-sdk PR 693).
- `include/rex/system/info/file.h`, `src/kernel/xboxkrnl/xboxkrnl_io_info.cpp`: X_FILE_BASIC_INFORMATION's attributes
  are a ULONG and padding (a u64 read the padding word), and setting basic information applies only the times, as the
  console keeps none of the attributes it is given (rexglue-sdk PR 691).
- `src/kernel/xam/xam_user.cpp`: a binary profile setting is copied only when it has data; memcpy from a null
  vector is undefined even for size 0 (rexglue-sdk PR 503: Gears of War crashed saving settings).
- `src/system/xam/content_manager.cpp`: the per-game profile folder is always `profile/User` (as before the Switch
  nickname became the profile's name), so saved settings and the port's language are found again and a nickname with
  characters the SD refuses does not stop them being written.
- `src/system/xfile.cpp`: a scatter read at explicit offset 0 reads from offset 0; it was taken as "the current
  position" (only -1 and -2 mean that).
- `src/system/xam/content_manager.cpp`: setting a save aside, putting one back and dropping it at close each run under
  the global lock, and a close drops the set-aside copy before the path leaves the rewriting list, so a listing or an
  existence check on another thread can no longer put an old save over one just written.
- `src/input/switch/switch_input_driver.cpp`: a controller inside its disconnect grace reports a neutral pad (no
  buttons, centred sticks) instead of its last state, so a dropout mid-drive does not hold the throttle or the trigger
  for up to a second.
- `src/system/kernel_state.cpp`: an overlapped completion reads the event, completion routine and context before it
  publishes the result; a game polling the result may reuse the structure the moment it sees it (kameo-nx 83fed1ab).
- `src/kernel/xboxkrnl/xboxkrnl_threading.cpp`: a guest spin lock still taken after 512 tries sleeps 10 us between
  tries instead of yielding: Horizon's yield only lets a thread of the same priority run, so the guest audio thread
  (0x2E) spinning on a lock held by a 0x3B thread on the same core could spin until the owner moved cores
  (MarathonRecomp-NX's fix for the same inversion).
- `src/core/threading_posix.cpp`: a thread creation refused for memory (ENOMEM) is tried again with half the stack,
  down to 256 KB, and logged (MarathonRecomp-NX: with 2 MB guest stacks a refused worker hung the console).
- `src/kernel/xam/xam_enum.cpp`: an overlapped XEnumerate that fails (the end of the list included) completes with
  ERROR_FUNCTION_FAILED and the real error as the extended error, as the console and xenia do; GTA V's enumeration
  code compares with 1627 (from futari-nx).
- `src/kernel/xam/xam_ui.cpp`, `src/kernel/xam/xam_misc.cpp`: five XAM functions GTA V imports were stubs whose result was
  their first argument: the marketplace download UI completes its overlapped with S_OK as if the player backed out,
  the marketplace UI shows the Guide for 500 ms (XN_SYS_UI true, then false from the timer queue), the gamer card
  for a XUID fails with ERROR_NOT_LOGGED_ON, XNetLogonGetTitleID returns the running title and
  XamBackgroundDownloadSetMode succeeds (from ketsui-nx and futari-nx).
- `src/system/xthread.cpp`: CheckTitleTermination reads the global terminate flag first and the current thread only
  when the title is ending; it ran at every guest wait and read the thread pointer (a call on the Switch) each time.
- `src/system/xam/content_manager.cpp`, `src/filesystem/devices/host_path_device.cpp`, `host_path_index.cpp`:
  Marketplace content folders are mounted read-only and without a tree index (the index would land in a `cache`
  folder beside the packages). GTA V's install parts part0-3.rpf live there and were mounted read-write, so none of
  the read caches saw them: on the console 1434 of their reads went straight to the SD with a 512 MB range cache on.
- `src/filesystem/devices/host_path_file.cpp`: the range and RAM cache id is keyed by the host path, as the block
  cache already was; the device-relative path made two read-only devices with the same file name share cached bytes.

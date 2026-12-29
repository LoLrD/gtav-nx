<!-- Contributed by BanhMi93P (spacemarine-nx) in this repository's pull request 4 (2026-12-19), kept as written. How the base took
its three code changes (reworked, so that every port stays safe): ports 985-987 in docs/ultimate-fixes.md.
  - 1 (.bss): port 985, as proposed.
  - 2 (genericDrops): port 986, reworked: the same list in tools/deko3d_variant_cache.py (generic_drops_wide; --generic
    makes those generic variants as well), a fallback to the classic generic variant a cache made before has, the key
    renut_deko3d_generic_drops_wide, and 945 left out (the export experiments draw differently on purpose).
  - 3 (REX_LOAD_UNALIGNED): port 987, as tools/vec_unaligned_loads.py's own definition (its PC view-border handling) added by
    tools/codegen_batch8.py only when the pch lacks one; nothing in the codegen template. -->

# Real-Hardware Optimization Study & Fixes (`spacemarine-nx` v1.0.0 → v1.0.1)

**Author:** [BanhMi93P](https://github.com/BanhMi93P)  
**Target Title:** *Warhammer 40,000: Space Marine* (Xbox 360 Base `0.0.0.3` + Title Update 4 / TU4, Title ID `5451082C`)  
**Hardware:** Real Nintendo Switch (stock handheld clocks: **CPU `1020.0 MHz` / GPU `460.8 MHz` / EMC `1331.2 MHz`**, 4-core Sphaira 39-bit forwarder, `banjo_system_core = 2`, native `deko3d`-only, `libnx 4.10+` TLS `0x180`)  
**Display Configuration:** `540p` internal (`960×540`) upscaled to `720p`, `SMAA Off`, `Medium` shadows, `Reduced` motion blur  
**Toolchain:** devkitA64 GCC `15.1.0`, `BANJO_PGO=use`, `BANJO_SWITCH_LTO=ON` (10 jobs), `SASRT_HOT_IN_PLACE=ON`, `BANJO_GENERATED_NO_TRAPPING_MATH=ON`, `uam110-sw8-bnx7`

---

## Summary

This pull request contributes three small, title-agnostic fixes discovered while applying the full `ULTIMATE-PERFORMANCE` stack (Ports 904/906, 571/572/706/713, localized-bulk expansion, Maxwell shader specializations, `banjo_deko3d_uam_pressure`, and a fresh real-Switch PGO+LTO retrain) to *Warhammer 40,000: Space Marine* (`v1.0.1`), along with the full hardware A/B measurements and negative findings (regressions we hit, measured, diagnosed, and reverted).

### Key Real-Switch Findings (Heavy Combat `kill_krooza` / `rgn_s02_r200`, Stock Handheld Clocks)

- **Sustained combat FPS:** `23.73 → 24.81–25.16 fps` (**`+4.55% to +5.41%` mean**; median `23.65 → 24.50 fps`, **`+3.59%`**; matched 50 s combat sequence `25.72 → 27.32 fps`, **`+6.2%`**).
- **Render thread busy time:** `15.43 → 14.55 ms/frame` (**`-5.7%`**).
- **Task worker CPU load (0..4):** `132.7% → 124.4%` (**`-8.3%`** of a core saved).
- **Total CPU load (`400%` = 4 cores):** `334.6% → 328.7%` (**`-5.9%`**, Core 3 idle headroom `11.6% → 12.7%`).
- **Shader stalls:** **`0 ms`** blocking compiles during gameplay (`470` DKSH hits on `deko3d_shaders_f77247.bin`).
- **NRO binary size:** `114.63 MB → 112.74 MB` (**`-1.89 MB`** vs `v1.0.0`, **`-19.03 MB`** vs our `.data`-bloated intermediate build).

---

## Code Fixes Included in This PR

### 1. Move `g_fast_pipelines` from `.data` to `.bss` (`app/src/renut_engine/gpu/render/draw.cpp`)

`FastPipeline` previously initialized `bool blend_used = true; bool provisional = true;`. Because any non-zero default member initializer forces a static array into `.data`, the entire `g_fast_pipelines[kFastPipelines]` table was serialized inside the NRO binary on disk (`6.0 MB` at `16,384` entries, **`18.35 MB`** when testing `32,768` entries with a `472 B` `PipelineKey`).

Changing both defaults to `false` moves the array to `.bss` with identical runtime virtual memory footprint:
- Every fast-path lookup (`same_inputs`) requires `e.pipeline != nullptr`.
- Both `blend_used` and `provisional` are unconditionally overwritten whenever an entry is populated.
- On `spacemarine-nx`, `.data` dropped **`21,157,616 B → 2,807,344 B`** (`-18.35 MB`) and the final NRO dropped from `131.78 MB` to **`112.74 MB`**.

### 2. Drop Round 3–5 / Port 461 Specialization IDs in `genericDrops()` (`app/thirdparty/plume/plume_deko3d.cpp`)

`genericDrops(uint32_t id)` previously dropped only `900, 901, 903–906, 909, 920–923, 929, 1000–1255`. When newer specialization constants (`926`, `932–945`, `950–973`, `1300–1355`, `1403`) were active and a specialized stage variant missed the DKSH cache, `generic()` kept those un-dropped constants, **missed the cache a second time**, and fell through to a **synchronous `uam` compile on the console** (causing up to `721 ms` and `530 ms` frame hitches in `banjo_profiler.log`).

Extending `genericDrops()` to include `926`, `932–945`, `950–973`, `1300–1355`, and `1403` guarantees the fallback hits the generic variant cleanly while the specialized variant compiles asynchronously on the background thread.

### 3. Define `REX_LOAD_UNALIGNED` for `codegen_batch8.py` `i355` (`sdk/resources/templates/codegen/pch_h.inja`, `tools/codegen_batch8.py`)

When `i355_lvsl_pair_unaligned_load` matched 6 sites during `spacemarine-nx` post-codegen, the generated code emitted `REX_LOAD_UNALIGNED(...)`, which was not defined in `pch_h.inja` nor injected via `pch_add(...)` inside `i355`. Defining `#ifndef REX_LOAD_UNALIGNED` using `REX_BSWAP128_TWO(simde_mm_loadu_si128(...))` (falling back to `REX_BSWAP128`) fixes the undeclared-identifier compile failure cleanly.

---

## Optimization Stack Measured on `spacemarine-nx`

| Phase | Changes Applied | Result |
| :--- | :--- | :--- |
| **Phase 2 (CPU & RT)** | Port 904 shared `REX_ADDR_D`; Port 906 `codegen_batch8.py` (**`37,651` sites / `515` files**); `localized_bulk.txt` expanded **`286 → 519`** (`+233` hot functions via profile safety filters); Ports 571/572/706/713 (`renut_reset_bound_in_place`, `renut_push_constants_skip_compare`, `renut_capture_give_batch_128`, `renut_render_hold_state_lock`, `renut_stage_peek_lead` / `_far`) | RT busy **`22.99 → 12.26 ms/f` (-47%)** vs early baseline; Core 3 command stage `0.0 ms` wait / `0` drains; push-constant dirty groups matched only `0.1–0.3%` (skipping 31/32 compares cleanly) |
| **Phase 3 v1 (Reverted)** | `PipelineKey` v9 (`472 B`), `kFastPipelines=32768`, `fetchconv_hi` (`1308–1347`), `scalespec` (`1350–1355`), `fltneg` (`1403`) *without* `uam_pressure` | **REGRESSED** to `19.0–22.4 fps`, RT `15.4–23.8 ms/f`, 11 hitches up to `721 ms` (see root causes below) |
| **Phase 3-fix (`ult-gpu-v2`)** | Fixed `genericDrops()`, reverted to compact v7 `PipelineKey` (`296 B`) + `kFastPipelines=16384` in `.bss`, enabled **`banjo_deko3d_uam_pressure = true`** (`UAM_BANJO_FLAGS=77247`), defaulted `pass_fltneg` (`1403=1u`) ON in GLSL (**`1,061` shaders, 0 extra variants**), rebuilt `deko3d_shaders_f77247.bin` (`6,876` variants from real-Switch + Ryu + PC lists + `38,901` predicted, `0` failed) | **`441/441` DKSH hits**, **`0` blocking compiles**, GPU **`30.5–37.3 ms/f`** (steady `33.6 ms/f` at stock `460.8 MHz`). Confirmed 100% guest-CPU bound (`waits = 0.0 / 0.0 / 0.0 / 0.0` on slow `58–61 ms` frames; `CPU 336–340%`) |
| **Phase 4 (`v1.0.1 final ult`)** | Fresh real-Switch `BANJO_PGO=generate` run (`679` instrumented objects, `banjo_pgo_1.stream` `11.0 MB`, `sum_max = 830,231,444`) → merged `679` `.gcda` → clean `BANJO_PGO=use` + 10-job LTO rebuild (**`0` coverage mismatch warnings**) | **Best build overall:** `-1.89 MB` NRO vs `v1.0.0`, **`+4.55%–+5.41%` mean FPS**, **`+6.2%` matched 50 s combat**, `-8.3%` Task Worker CPU |

---

## Maxwell `uam.exe` GPR & Code-Size Study (Important Negative Finding)

### 1. Why `fetchconv_hi` Regressed Without `banjo_deko3d_uam_pressure`

On 15 of the heaviest multi-texture pixel shaders in *Space Marine* (`0` bytes of local-memory scratch in all rows), measured offline with `uam.exe`:

| Configuration | Total Code Size (15 PS) | Total GPRs | Notes |
| :--- | ---: | ---: | :--- |
| Baseline `v1.0.0` (`flags=1471`, `926` plain) | `173,312 B` | `706` (`44–52r`) | Reference |
| `+fetchconv_hi` (`flags=1471`, **no** `uam_pressure`) | `114,176 B` (`-34.1%`) | **`714` (+8r worse)** | Pushed `48r → 49r` across the Maxwell occupancy cliff (10 → 8 warps/SM) |
| Baseline + `uam_pressure` (`flags=77247`) | `173,312 B` | **`618` (-88r)** | `52→45r`, `48→42r`, `44→33r` |
| **`+fetchconv_hi` + `uam_pressure` (`flags=77247`)** | **`115,200 B` (`-33.5%`)** | **`589` (-117r)** | Drops every `48–54r` shader down to **`33–42r`** |

**Takeaway for other ports:** Enabling `fetchconv_hi` (slots `8–15`) **without** `banjo_deko3d_uam_pressure` (`77247`) shrinks instruction count dramatically but can *increase* GPR pressure across Tegra X1's 48-GPR occupancy cliff. Furthermore, slots `9, 10, 13, 14` in Space Marine were **81–100% non-plain** (sRGB / signed normals), so naive plain-only (`0x8000`) variant prediction misses the cache and triggers fallback regressions unless real gameplay `pipeline_list.bin` captures non-plain words.

### 2. Top 40 Largest Pixel Shaders: `uam_pressure` + Default-ON `pass_fltneg` (`1403=1u`)

| Configuration | Total Code Size (40 PS) | Total GPRs | Scratch | vs Baseline |
| :--- | ---: | ---: | ---: | :--- |
| Baseline (`flags=1471`) | `388,608 B` | `1,908` | `0` | — |
| `uam_pressure` (`flags=77247`) | `390,656 B` | `1,748` | `0` | **`-160` GPRs** |
| **`uam_pressure` (`77247`) + `pass_fltneg` (`1403=1u`)** | **`390,144 B`** | **`1,736`** | **`0`** | **`-172` GPRs** (`37` better, `2` same, `1` worse) |

Making `pass_fltneg` default ON (`1u`) in GLSL (reading `-FLT_MAX` from `SharedConstants::pad_1512[1]` / `g_UboShared.v[94u].w`) saved an additional `12` GPRs across the top 40 PS with **zero extra specialization constants, zero extra DKSH variants, and zero `PipelineKey` growth**.

### 3. Why `kFastPipelines = 32768` Hurt Render-Thread Performance

With a `472 B` v9 `PipelineKey`, `FastPipeline` grew to `560 B`. At `32,768` entries, `g_fast_pipelines` reached **`18.35 MB`** — **>9× the Cortex-A57's 2 MB L2 cache**. Combined with unconditional `1403` mismatches against an existing v7 `pipeline_list.bin`, RT busy time regressed from `12.26 ms/f` to `15.37–23.84 ms/f`. Reverting to compact v7 (`296 B`) and `kFastPipelines = 16384` in `.bss` (`6.0 MB`) restored RT speed immediately.

---

## Real-Switch A/B Comparison Tables

All runs were captured on the **same Nintendo Switch** at **stock handheld clocks (`CPU 1020.0 / GPU 460.8 / EMC 1331.2 MHz`)**, `540p`, identical combat arena (`kill_krooza` / `rgn_s02_r200`), excluding boot/menu/loading windows (`GAMEPLAY`, `LoadManager < 5%`, active audio `>= 400/476`).

### Steady Combat Summary (All Windows)

| Build | Log Level | Duration | FPS Mean | FPS Median | FPS Min–Max | Avg Frame Time | RT Busy | CPU Total (`400%`) | Task Workers | Core 3 Idle | NRO Size |
| :--- | :---: | :---: | ---: | ---: | :---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `v1.0.0` Original Release | `warn` | 100 s (`n=10`) | `23.73` | `23.65` | `21.0–30.4` | `42.63 ms` | `15.43 ms` | `334.6%` | `132.7%` | `11.6%` | `114.63 MB` |
| `v1.0.1` Test 1 (`final ult`) | `info` | 120 s (`n=12`) | **`25.16`** | `24.30` | `21.2–31.5` | **`40.24 ms`** | `15.01 ms` | **`328.5%`** | `126.6%` | **`12.8%`** | **`112.74 MB`** |
| **`v1.0.1` Test 2 (`final ult`)** | **`warn`** | **110 s (`n=11`)** | **`24.81`** | **`24.50`** | **`21.1–31.5`** | **`40.89 ms`** | **`14.55 ms`** | **`328.7%`** | **`124.4%`** | **`12.7%`** | **`112.74 MB`** |
| **Delta (`Test 2 warn` vs `v1.0.0`)** | same | — | **`+4.55%`** | **`+3.59%`** | higher floor & peak | **`-1.74 ms (-4.1%)`** | **`-0.88 ms (-5.7%)`** | **`-5.9%`** | **`-8.3%`** | **`+1.1%`** | **`-1.89 MB`** |

### Matched 5-Window Final Combat Sequence (Identical 50 s Segment)

| Build | Per-Window FPS (5 × 10 s) | 50 s Mean FPS | vs `v1.0.0` |
| :--- | :---: | ---: | :---: |
| `v1.0.0` Original Release (`w13..w17`) | `23.9 → 25.8 → 30.4 → 24.5 → 24.0` | `25.72 fps` | — |
| `v1.0.1` Test 1 (`info`, `w18..w22`) | `24.0 → 28.2 → 31.5 → 23.5 → 25.3` | `26.50 fps` | `+3.0%` |
| **`v1.0.1` Test 2 (`warn`, `w12..w16`)** | **`25.9 → 29.7 → 31.5 → 24.5 → 25.0`** | **`27.32 fps`** | **`+6.2%` (`+1.60 fps`)** |

### Why Real-Switch Gains Plateau Around `+4–6%` in Heavy Combat

Telemetry from `spacemarine_switch.log` (`info` run) proves that after `uam_pressure` (`77247`) + `pass_fltneg`, GPU time sits at **`~32.5 ms/f`** (~30 FPS ceiling) and Render Thread at **`~14.5 ms/f`**, with **`waits = 0.0 / 0.0 / 0.0 / 0.0`** on slow frames. Heavy combat is strictly bound by **guest simulation/AI/physics CPU (`Main XThread 50.8%`, `SimulationThread 43.1%`, `Task workers 124.4%`)** near the physical throughput ceiling of 4 Cortex-A57 cores at `1020 MHz`.

---

## Upstream Notes & Future Work

- **Check for other titles:** Any title using `codegen_batch8.py` `i355` should pick up the `REX_LOAD_UNALIGNED` guard in `pch_h.inja` / `codegen_batch8.py`.
- **Title-specific optimization reminder:** Always re-run a real-Switch `BANJO_PGO=generate` session after expanding `localized_bulk.txt` or adding `codegen_batch8.py` — our pre-retrain build (`ult-gpu-v2`) with `+233` unprofiled functions actually dipped to `19.9–26.7 fps` until retrained with fresh Switch `.gcda` counts.
- **Note on `banjo_deko3d_uam_pressure`:** Because `flags == 77247` selects `deko3d_shaders_f77247.bin` instead of `deko3d_shaders.bin`, shipping releases only need to distribute the single matching cache file (no duplicate cache needed).

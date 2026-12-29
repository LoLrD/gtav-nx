// tabletennis-nx (2026-12-27): what every hand-written native of this folder is compiled with. One translation unit holds them
// all (cpu/tabletennis_natives.cpp); the copies call them through hot/tabletennis_hand_physics.h. The bench
// (tools/native_bench/nb.py) compiles one at a time with the same flags.
#pragma once
#ifndef REX_GUEST_TU
#define REX_GUEST_TU 1
#endif
#include "renut_pch.h"
// The Switch: x27 holds the registers' address for all of the game's code, and a native calls the game's functions plainly. This
// reserves it here. Not from the precompiled header: GCC forgets it then (the header says so; tools/fixed_ctx_check.py finds it).
#include <rex/ppc/fixed_ctx.h>

#include "cpu/banjo_hot_common.h"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

// rex/ppc/fixed_ctx.h: the registers live in x27 on the Switch; a restricted PPCContext argument would lie about them.
#if defined(REX_FIXED_CTX)
#define __restrict
#endif

#include "cpu/hot/natives/tt_simd.h"

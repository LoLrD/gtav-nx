// sub_822484B8 - an animation curve of packed 16-bit samples, read at a time (a virtual function of its class, vtable 0x8204FAAC).
//
//   r3 = the curve (anim_frame.h), f1 = the time in samples, r5 = where the float goes. Returns nothing.
//
//     i = floor(f1), f = f1 - i
//     f > 0.999: sample i + 1;   f > 0.001: sample i + (sample i+1 - sample i) * f;   else sample i
//     sample k = u16[k] * scale / 65500 + bias, k held inside the curve
//
// The game converts the floor through memory, then calls a function a sample, which clamps, loads the header and unpacks one
// value. Here the place is worked out once (one floor, two compares), and the two samples, which lie side by side, are loaded
// with one load and unpacked as one vector. n_82249590 reads its curves with the same code and no call; this is for the
// callers that still come through the vtable.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 68 cycles against 40 (59 %) and 49 against 33 (67 %), by the time asked for.
#pragma once
#include "cpu/hot/natives/anim_frame.h"

namespace tt::native {

inline bool n_822484B8(PPCContext& ctx, uint8_t* base) {
  using namespace anim;
  ctx.fpscr.disableFlushMode();
  const uint8_t* const curve = at(base, ctx.r3.u32);
  const uint32_t out = ctx.r5.u32;
  const Place p = Locate(ctx.f1.f64, ld16(curve + 12));
  const uint8_t* const sample = at(base, ld32(curve + 8)) + 2 * ptrdiff_t(p.first);
  float v;
  if (p.reading == kOne) {
    v = UnpackedOne(sample, curve);
  } else if (p.reading == kTwo) [[likely]] {
    v = Between(Unpacked(sample, curve), p.fraction);
  } else {
    const float end = UnpackedOne(sample, curve);
    v = Between({end, end}, p.fraction);
  }
  stf(at(base, out), v);
  CardOf(base, out);
  return true;
}

}  // namespace tt::native

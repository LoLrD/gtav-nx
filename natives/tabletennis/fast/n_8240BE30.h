// sub_8240BE30 - an object on the Flash stage takes a new matrix from the timeline: r3 = its block (object + 8), r4 = the matrix
// (float[6]: xx xy yx yy tx ty). Returns nothing.
//
// The matrix is taken apart into rotation, scale and skew, kept that way, and put together again with what a script has set
// instead: tt_swf_matrix.h has the layout and the formulas. All but one of the matrices recorded have yx = 0, where the original still
// runs two square roots and divisions, an asin and two matrix products through memory to come back to the scale it began with.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 518 cycles against 45 (9 %).
#pragma once
#include "cpu/hot/natives/tt_swf_matrix.h"

namespace tt::native {

inline bool n_8240BE30(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.disableFlushMode();
  const uint8_t* const p = at(base, ctx.r4.u32);
  return swf::Place(base, ctx.r3.u32, {ldf(p), ldf(p + 4), ldf(p + 8), ldf(p + 12), ldf(p + 16), ldf(p + 20)});
}

}  // namespace tt::native

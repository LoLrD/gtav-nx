// sub_8215B490 - an effect begins: a technique is chosen for its state, and what its passes set is to be collected (or not).
//
//   r3 -> the reference to the effect's state (n_82159148.h), r4 = the technique's handle, r5 = a byte: collect the states set.
//   Returns (r3) the technique's number of passes.
//
// draw::BeginEffect (draw_state.h) is the work; sub_820F0C20's native has it inline.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 56 cycles against 29 (52 %; 133 and 73 instructions).
//
// It never declines. Returns a value: r3.
#pragma once
#include "cpu/hot/natives/draw_state.h"

namespace tt::native {

inline bool n_8215B490(PPCContext& ctx, uint8_t* base) {
  const uint32_t r1 = ctx.r1.u32, technique = ctx.r4.u32;
  ctx.r1.u64 = r1 - 160;
  st32(at(base, r1 + 28), technique);  // its argument's place in the caller's frame
  const uint32_t passes = draw::BeginEffect(ctx, base, ctx.r3.u32, technique, (ctx.r5.u32 & 0xFFu) != 0);
  ctx.r1.u64 = r1;
  ctx.r3.u64 = passes;
  return true;
}

}  // namespace tt::native

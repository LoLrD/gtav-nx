// sub_82341AA0 - carries a cloth along with its wearer: the free particles move by a part of the way the wearer's root went in
// this step, now and a step ago alike, so that their speed stays.
//
//   r3 = the cloth (cloth_steps.h has its layout and the formula). A cloth without a wearer stays where it is.
//
// The game walks the two arrays with one particle a pass, each value through its register file in memory. Here the way is
// worked out once and four particles (eight vectors) move a pass. The cloth's step (n_82342BF0.h), the game's only caller,
// does the same within its own pass over the particles and does not come here: this one serves the copy of that function.
//
// Declined: arrays that overlap (never seen).
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 1,184 particles, 80 of them fixed, 14,418 cycles against 6,149 (43 %); 24 particles 330 against 165.
#pragma once
#include "cpu/hot/natives/cloth_steps.h"

namespace tt::native {

inline bool n_82341AA0(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_steps;
  const uint32_t cloth = ctx.r3.u32;
  const uint8_t* const c = at(base, cloth);
  const uint32_t root = ld32(c);
  if (root == 0) return true;
  const Particles p = Find(base, c);
  const int32_t from = int32_t(ld32(c + 8)), end = int32_t(ld16(c + 32));
  if (!Apart(p, end - from)) [[unlikely]] return false;
  ctx.fpscr.enableFlushMode();
  const Step s{Carried(base, cloth, at(base, root)), zero(), zero()};
  if (from < end) Run<true, false>(p, from, end, s), Mark(base, p, from, end);
  return true;
}

}  // namespace tt::native

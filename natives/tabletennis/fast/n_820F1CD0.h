// sub_820F1CD0 - draws the geometries of a skinned model whose material belongs in one bucket (opaque, transparent, ...).
//
//   r3 = the model, r4 = the group of materials (draw_state.h, "a model's geometries"), r5 -> the bones' matrices, r6 = how many,
//   r7 = the bucket, r8 = the level of detail
//
//   for each geometry: its material, or the one that is forced on everything (0x82616730); not of this bucket: passed over; a list is
//   being made (0x825FB5B0): added to it (sub_820F0B70); else drawn now (the material's entry +16, sub_820EFCB0), its effect left open
//   for the next geometry if that has the same.
//
// It is called for every bucket, and a model's three or four geometries are in one or two of the 32: 38 of 44 recorded calls find
// nothing. So the search is a leaf that needs no stack, writes nothing and calls nothing: the tables' addresses and the forced
// material are read once (nothing can change them before a match), the bucket is compared in the material's halfword as it lies in
// memory, and a forced material is looked at once, not once a geometry. The copy opens its frame, keeps eleven registers in guest
// memory and does all of it for each geometry.
// From the first match on, draw::DrawFrom: the list's and the material's functions are written in.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// nothing in the bucket 54 cycles against 25 (46 %; 140 and 72 instructions). With geometries drawn, without what both call
// (sub_82159148, sub_8215A370, sub_820EE710, sub_8244A540), 716 against 427 (60 %) to 1,495 against 774 (52 %).
//
// It never declines and returns nothing.
#pragma once
#include "cpu/hot/natives/draw_state.h"

namespace tt::native {

inline bool n_820F1CD0(PPCContext& ctx, uint8_t* base) {
  const uint32_t model = ctx.r3.u32, bits = draw::BucketBits(ctx.r7.u32);
  const uint8_t* const m = at(base, model);
  const uint8_t* const group = at(base, ctx.r4.u32);
  const uint32_t count = ld16(m + 22);
  const uint32_t first = draw::Find(base, group, bits, m, ld32(at(base, draw::kForced)), 0, count);
  if (first == count) [[likely]] return true;
  const uint32_t r1 = ctx.r1.u32;
  ctx.r1.u64 = r1 - 176;
  draw::DrawFrom<true>(ctx, base, draw::Walk{group, bits, ctx.r8.u32, ctx.r5.u32}, model, ctx.r6.u32, first, 0);
  ctx.r1.u64 = r1;
  return true;
}

}  // namespace tt::native

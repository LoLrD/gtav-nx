// sub_82343040 - one step of the net: 446 free particles, 1384 constraints, five sweeps; the cloth's step (n_82342BF0.h) without a
// wearer, against bodies that move by themselves (the ball).
//
//   r3 = the net (cloth_steps.h has its layout), f1 = the step's length, r5 -> the bodies (their list, +4 how many), r6 -> their
//   matrices a step ago. r4 is not read.
//
//   1. each body against the net's plane, by sub_8233AFB8
//   2. Verlet: P' = P, P = P + ((P - P') * keep + gravity * t * t)
//   3. a sweep over the constraints that damps, another over those that only stretch where +156 is set, then +56 - 1 plain
//      sweeps with the bodies' collisions after every +58 of them and once more at the end
//
// All but 2 is done by functions of their own. 2 is the cloth's pass over the particles, four at a time, without the carrying: what goes
// to "a step ago" is what lies in "now", bit for bit, so it needs no second byte reversal. The game first asks for all
// lines of the constraints and the particles (270 of 128 bytes, two of this core's each); here each loop asks for its own.
//
// Declined: arrays of particles that overlap (never seen).
//
// Cortex-A57 (llvm-mca): 6 cycles a particle, the game's code 20; with the lines asked for, a step's own work is 2700 cycles, the
// game's 9600.
#pragma once
#include "cpu/hot/natives/cloth_steps.h"

REX_EXTERN(sub_8233AFB8);
REX_EXTERN(sub_8233B100);

namespace tt::native {

inline bool n_82343040(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_steps;
  const uint32_t net = ctx.r3.u32, bodies = ctx.r5.u32, places = ctx.r6.u32, caller = ctx.r1.u32, frame = caller - 192u;
  uint8_t* const c = at(base, net);
  const Particles p = Find(base, c);
  const uint32_t now = ld32(c + 28);
  if (!Apart(p, int32_t(ld32(c + 52)) - int32_t(ld32(c + 8)))) [[unlikely]] return false;

  const float keep = ldf(c + 64);
  const float stack_w = ldf(at(base, frame + 92));
  const auto with_bodies = [&](auto& collide) {
    ctx.r3.u64 = net, ctx.r4.u64 = bodies, ctx.r5.u64 = places;
    collide(ctx, base);
  };
  ctx.r1.u64 = frame;
  const Step s = Begin(base, net, ctx.f1.f64, stack_w);
  with_bodies(sub_8233AFB8);

  ctx.fpscr.enableFlushMode();
  const int32_t from = int32_t(ld32(c + 8)), end = int32_t(ld32(c + 52));
  if (from < end) Run<false, true>(p, from, end, s), Mark(base, p, from, end);

  const uint32_t records = ld32(c + 160);
  DampedSweep(ctx, base, ld32(c + 48), now, ld32(c + 36), records, kOnes, ldf(c + 140));
  if (c[156] != 0) DampedSweep(ctx, base, ld16(c + 172), now, ld32(c + 36), ld32(c + 168), kZeros, ldf(c + 140));
  for (int32_t sweep = 1; sweep < int32_t(ld16(c + 56)); sweep += int32_t(ld16(c + 58))) {
    for (int32_t k = 0; k < int32_t(ld16(c + 58)) && k + sweep < int32_t(ld16(c + 56)); ++k) Sweep(ctx, base, ld32(c + 48), now, records, ldf(c + 144));
    with_bodies(sub_8233B100);
  }
  with_bodies(sub_8233B100);
  ctx.r1.u64 = caller;
  End(base, net, keep);
  return true;
}

}  // namespace tt::native

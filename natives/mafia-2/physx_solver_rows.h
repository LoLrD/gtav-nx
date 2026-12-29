// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_native_physx_solve.h. Reference code
// of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. PhysX 2.x: the solver's two row loops,
// 88F89FA8 (one-dimensional rows) and 88F8AD18 (block rows, only when they are 16-byte aligned), NEON.
#pragma once

// mf2_nx (2026-12-17): two of the PhysX solver's row loops as native code (mf2_native_physx_solve).
//   Solve1D          sub_88F89FA8: the one-dimensional constraint rows of a pair of bodies (joints, contacts' rows):
//                    the earlier form of PhysX 3.4's solve1D (LowLevelDynamics/src/DySolverConstraints.cpp);
//   Solve1DAngular   sub_88F8AD18: the rows that act on the two bodies' angular velocities alone, through each body's
//                    inverse inertia.
// The game's PhysX (2.8, compiled into Mafia2_ReleaseDLL) has them as VMX code, and so does the open PhysX source
// (four-float vectors): they stay single-precision vector code here, every operation the recompiled code's, in its
// order, with its rounding and its zero-sign rules (vnmsubfp's, the three-element sum in double truncated to float):
// the same bits in guest memory (tools/native_physx_solve_test compares every word and store card with the generated
// functions on random rows; where a value is a NaN it is a NaN in both, its sign and payload the operand order's).
//
// What is saved: the recompiled loop keeps its VMX registers in the context (some sixty vector loads and stores of
// the context an iteration), swaps every vector's bytes through a table, stores single elements through a lane index
// computed at run time, and tests the flush mode in the loop.
//
// A constraint: +1 the row count less one, +2 flags (0x10 / 0x20: the first / second body takes the impulse), +4 / +8
// the two bodies, +16 the rows, 128 bytes each. A row of Solve1D (vectors of four floats, w the fourth):
//   +0   the first body's linear projection, w the velocity multiplier's partner (see the loop)
//   +16  the second body's linear projection          +32  the first body's angular projection
//   +48  the second body's angular projection         +64  the first body's angular response
//   +80  the second body's angular response           +96  x the applied impulse, y its upper bound, z its lower
//                                                          bound, w the constant
// A body: +0 the linear velocity, +16 the angular state, +44 the inverse mass, +60 / +72 / +84 the inverse inertia's
// three columns.

#include <arm_neon.h>

#include <cstdint>
#include <cstring>

#include <rex/ppc.h>
#include <rex/ppc/vmx_fp.h>

namespace mf2::physx_solve {

using F4 = float32x4_t;

inline uint32_t LU(const uint8_t *base, uint32_t ea) {
  uint32_t u;
  std::memcpy(&u, base + ea, 4);
  return __builtin_bswap32(u);
}
inline void Card(uint8_t *base, uint32_t ea) { base[ea >> 12] = 0; }  // the store card (REX_CARD)
// lvx / stvx: the 16 bytes at the address rounded down to 16; lane i = the guest's word i.
inline F4 LV(const uint8_t *base, uint32_t ea) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(base + (ea & ~0xFu)))); }
inline void SV(uint8_t *base, uint32_t ea, F4 v) {
  ea &= ~0xFu;
  vst1q_u8(base + ea, vrev32q_u8(vreinterpretq_u8_f32(v)));
  Card(base, ea);
}
// lvlx with lvrx 16 bytes on, or'ed: the 16 bytes at the address, wherever it is.
inline F4 LVU(const uint8_t *base, uint32_t ea) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(base + ea))); }
// Word 0 of lvlx: the float at the address; when the address's 16-byte block ends inside it, only the bytes up to the
// block's end (the others zero).
inline float Word0(const uint8_t *base, uint32_t ea) {
  const uint32_t left = 16 - (ea & 15);
  uint32_t raw = 0;
  std::memcpy(&raw, base + ea, left < 4 ? left : 4);
  raw = __builtin_bswap32(raw);
  float f;
  std::memcpy(&f, &raw, 4);
  return f;
}
// vmaddfp a, b, c: a * b + c, fused (FMLA).
inline F4 Madd(F4 a, F4 b, F4 c) { return vfmaq_f32(c, a, b); }
// vnmsubfp a, b, c: -(a * b - c), fused, then negated: a * b = c gives -0, as on the PowerPC (c - a * b would give
// +0). The fused result is kept in its register before the negation, so the compiler cannot fold the two into one
// instruction with the other zero (rex/ppc/fpu_fma.h's way).
inline F4 Nmsub(F4 a, F4 b, F4 c) {
  F4 t = vfmaq_f32(vnegq_f32(c), a, b);
  __asm__("" : "+w"(t));
  return vnegq_f32(t);
}
// The same on one float, the second factor lane 3 (w) of a vector.
inline float NmsubW(float a, F4 b, float c) {
  float t = vfmas_laneq_f32(-c, a, b, 3);
  __asm__("" : "+w"(t));
  return -t;
}
// vmaxfp / vminfp on one float (FMAX / FMIN: a NaN gives a NaN, +0 is above -0; not fmaxnm / fminnm).
inline float Max(float a, float b) {
  float r;
  __asm__("fmax %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
inline float Min(float a, float b) {
  float r;
  __asm__("fmin %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
// A float where stvewx puts a splat's element: the word at the address rounded down to 4.
inline void SW(uint8_t *base, uint32_t ea, float f) {
  ea &= ~3u;
  uint32_t raw;
  std::memcpy(&raw, &f, 4);
  raw = __builtin_bswap32(raw);
  std::memcpy(base + ea, &raw, 4);
  Card(base, ea);
}
// vmsum3fp: the products of x, y, z in double, summed (x + z) + y, cut to a float toward zero (rex::ppc::vmx_dot3_ps).
inline float Dot3(F4 a, F4 b) {
  const float64x2_t xy = vmulq_f64(vcvt_f64_f32(vget_low_f32(a)), vcvt_f64_f32(vget_low_f32(b)));
  const float64x2_t zw = vmulq_f64(vcvt_high_f64_f32(a), vcvt_high_f64_f32(b));
  return rex::ppc::vmx_dot_sum((vgetq_lane_f64(xy, 0) + vgetq_lane_f64(zw, 0)) + vgetq_lane_f64(xy, 1));
}
// The same with (1, 1, 1): the sum of x, y, z (PhysX's V3SumElems; the game's code unpacks a zero colour for the ones).
inline float Sum3(F4 a) {
  const float64x2_t xy = vcvt_f64_f32(vget_low_f32(a)), zw = vcvt_high_f64_f32(a);
  return rex::ppc::vmx_dot_sum((vgetq_lane_f64(xy, 0) + vgetq_lane_f64(zw, 0)) + vgetq_lane_f64(xy, 1));
}
inline F4 And(F4 v, uint32x4_t mask) { return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v), mask)); }

// sub_88F89FA8(constraint r3): returns the rows' size in r3.
inline void Solve1D(PPCContext &ctx, uint8_t *base) {
  const uint32_t self = ctx.r3.u32;
  const uint32_t body1 = LU(base, self + 8), body0 = LU(base, self + 4);
  const uint32_t flags = base[self + 2], rows = uint32_t(base[self + 1]) + 1;
  const uint32x4_t takes0 = vdupq_n_u32(flags & 0x10 ? ~0u : 0u), takes1 = vdupq_n_u32(flags & 0x20 ? ~0u : 0u);
  const F4 inv_mass1 = vdupq_n_f32(Word0(base, body1 + 44)), inv_mass0 = vdupq_n_f32(Word0(base, body0 + 44));
  F4 lin0 = LV(base, body0), ang0 = LV(base, body0 + 16), lin1 = LV(base, body1), ang1 = LV(base, body1 + 16);
  uint32_t row = self + 16;
  for (uint32_t i = 0; i < rows; ++i, row += 128) {
    const F4 r0 = LV(base, row), r1 = LV(base, row + 16), r2 = LV(base, row + 32), r3 = LV(base, row + 48);
    const F4 r4 = LV(base, row + 64), r5 = LV(base, row + 80), r6 = LV(base, row + 96);
    // the pair's velocity along the row
    const F4 v = Nmsub(r3, ang1, Nmsub(r1, lin1, Madd(r2, ang0, vmulq_f32(r0, lin0))));
    // From here on the recompiled code works on splats and reads element 0 of the results: one float each here.
    const float applied = vgetq_lane_f32(r6, 0), r5w = vgetq_lane_f32(r5, 3);
    const float t = vmuls_laneq_f32(vgetq_lane_f32(r1, 3), vdupq_n_f32(vgetq_lane_f32(r6, 3) - Sum3(v)), 0);
    const float u = NmsubW(vgetq_lane_f32(r0, 3), r2, t);
    const float w = NmsubW(r5w, r3, t);
    const float x = NmsubW(applied, r3, u);
    SW(base, row + 92, vfmas_laneq_f32(r5w, w, r4, 3));
    // the impulse, between its bounds
    const float force = Min(vgetq_lane_f32(r6, 1), Max(vgetq_lane_f32(r6, 2), vfmas_laneq_f32(applied, x, r4, 3)));
    const F4 delta = vdupq_n_f32(force - applied);
    SW(base, row + 96, force);
    const F4 d1 = And(delta, takes1), d0 = And(delta, takes0);
    const F4 push0 = vmulq_f32(d0, r0);
    ang0 = Madd(r4, d0, ang0);
    const F4 push1 = vmulq_f32(d1, r1);
    ang1 = Nmsub(r5, d1, ang1);
    lin0 = Madd(inv_mass0, push0, lin0);
    lin1 = Nmsub(push1, inv_mass1, lin1);
  }
  SV(base, LU(base, self + 4), lin0);
  SV(base, LU(base, self + 4) + 16, ang0);
  SV(base, LU(base, self + 8), lin1);
  SV(base, LU(base, self + 8) + 16, ang1);
  ctx.r3.u64 = (rows << 7) & 0xFFFFFF80u;
}

// sub_88F8AD18(constraint r3): returns the rows' size in r3. The rows as Solve1D's; the linear projections' places
// hold the two angular ones (+0, +16). Left to the game's function (false, nothing touched) when the rows are not on
// 16 bytes: it reads four of the w elements with lvlx, which then takes part of a word.
inline bool Solve1DAngular(PPCContext &ctx, uint8_t *base) {
  const uint32_t self = ctx.r3.u32;
  if (self & 15)
    return false;
  const uint32_t body0 = LU(base, self + 4), body1 = LU(base, self + 8);
  const uint32_t flags = base[self + 2], rows = uint32_t(base[self + 1]) + 1;
  F4 ang0 = LVU(base, body0 + 16), ang1 = LVU(base, body1 + 16);
  const F4 zero = vdupq_n_f32(0.0f);
  F4 i0x = zero, i0y = zero, i0z = zero, i1x = zero, i1y = zero, i1z = zero;
  uint32x4_t takes0 = vdupq_n_u32(0), takes1 = vdupq_n_u32(0);
  if (flags & 0x10) {
    takes0 = vdupq_n_u32(~0u);
    i0x = LVU(base, body0 + 60);
    i0y = LVU(base, body0 + 72);
    i0z = LVU(base, body0 + 84);
  }
  if (flags & 0x20) {
    takes1 = vdupq_n_u32(~0u);
    i1x = LVU(base, body1 + 60);
    i1y = LVU(base, body1 + 72);
    i1z = LVU(base, body1 + 84);
  }
  uint32_t row = self + 16;
  for (uint32_t i = 0; i < rows; ++i, row += 128) {
    const F4 r0 = LV(base, row), r1 = LV(base, row + 16), r2 = LV(base, row + 32), r3 = LV(base, row + 48);
    const F4 r4 = LV(base, row + 64), r5 = LV(base, row + 80), r6 = LV(base, row + 96);
    const float applied = vgetq_lane_f32(r6, 0), r5w = vgetq_lane_f32(r5, 3);
    const float rest = vgetq_lane_f32(r6, 3) - (Dot3(r0, ang0) - Dot3(r1, ang1));
    const float t = vmuls_laneq_f32(vgetq_lane_f32(r1, 3), vdupq_n_f32(rest), 0);
    SW(base, row + 92, vfmas_laneq_f32(r5w, NmsubW(r5w, r3, t), r4, 3));
    const float u = NmsubW(applied, r3, NmsubW(vgetq_lane_f32(r0, 3), r2, t));
    const float force = Min(vgetq_lane_f32(r6, 1), Max(vgetq_lane_f32(r6, 2), vfmas_laneq_f32(applied, u, r4, 3)));
    const F4 delta = vdupq_n_f32(force - applied);
    SW(base, row + 96, force);
    const F4 p1 = vmulq_f32(r1, And(delta, takes1)), p0 = vmulq_f32(r0, And(delta, takes0));
    // each body's inverse inertia times its push
    const F4 turn1 = vfmaq_laneq_f32(vfmaq_laneq_f32(vmulq_laneq_f32(i1x, p1, 0), i1y, p1, 1), i1z, p1, 2);
    const F4 turn0 = vfmaq_laneq_f32(vfmaq_laneq_f32(vmulq_laneq_f32(i0x, p0, 0), i0y, p0, 1), i0z, p0, 2);
    ang1 = vsubq_f32(ang1, turn1);
    ang0 = vaddq_f32(ang0, turn0);
  }
  uint32_t to = LU(base, self + 4) + 16;
  SW(base, to, vgetq_lane_f32(ang0, 0));
  SW(base, to + 4, vgetq_lane_f32(ang0, 1));
  SW(base, to + 8, vgetq_lane_f32(ang0, 2));
  to = LU(base, self + 8) + 16;
  SW(base, to, vgetq_lane_f32(ang1, 0));
  SW(base, to + 4, vgetq_lane_f32(ang1, 1));
  SW(base, to + 8, vgetq_lane_f32(ang1, 2));
  ctx.r3.u64 = (rows << 7) & 0xFFFFFF80u;
  return true;
}

}  // namespace mf2::physx_solve

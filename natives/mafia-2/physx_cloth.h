// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_native_cloth.h. Reference code of
// the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. PhysX 2.x cloth: the constraint pass,
// 88F5A3F8, with the arccosine it calls in line.
#pragma once

// mf2_nx (2026-12-18): the cloth solver's constraint pass as native code (mf2_native_cloth).
//   SolveConstraints   sub_88F5A3F8: one pass over a cloth's constraints, each a position-based correction of its
//                      particles (the game's PhysX 2.8 cloth, compiled into Mafia2_ReleaseDLL). The open PhysX
//                      releases' cloth solvers and Position Based Dynamics (Mueller et al., 2006) have the same steps:
//                      a distance constraint moves its two particles along their difference, each by its share of the
//                      inverse masses; the dihedral bending moves the four particles of two triangles along the angle's
//                      gradients;
//   Acos               sub_88F5A238, the arccosine the bending calls: a polynomial in |x| and sqrt(1 - |x|) (one
//                      Newton step on vrsqrtefp), with pi / 2 taken off.
// The worker threads' hottest game function in the car scene of chapter 2 (3.8 % of their samples, 2026-12-17).
// Everything stays single-precision vector code, every operation the recompiled code's, in its order and with its
// operands in their order (which NaN an operation hands on), its estimates (vrefp, vrsqrtefp, vlogefp, vexptefp: the
// 360's own tables, rex/ppc/estimates.h), its fused multiply-adds and its three-element sums (rex/ppc/vmx_fp.h): the
// same bits in guest memory (tools/native_cloth_test compares every word and store card with the generated function
// on random cloths).
//
// What is saved: the recompiled loop keeps half of its vector registers in the context (370 loads and stores of the
// context in its 555 instructions), swaps every vector's bytes through a table, stores the positions a byte at a time
// (stvrx), and loads the solver's constants again in every constraint.
//
// The solver (r3): +76 the stretching stiffness, +80 the bending stiffness, +124 the tear factor, +128 the solver
// iterations n, +168 the cloth's flags (as NxClothFlags has them: 0x40 bending, 0x80 orthogonal bending), +208 the
// orthogonal bending's form (0: the two edges' midpoints, 1: the dihedral angle), +0x2161C the particles' address,
// +0x21680 / +0x21684 the constraints' first and end. The stiffnesses are taken per pass, 1 - (1 - k)^(1 / n), so that
// the n passes of a step give k (a pow of the game's own: log2 and exp2 polynomials with the estimates).
// A particle, 32 bytes: +0 the position (x, y, z), +12 the inverse mass, +16 the attachment (cleared when it tears),
// +28 flags: 0x802 fixed (inverse mass 0, the float at 0x88000844), 0x1 attached and 0x100 tearable (a stretched
// edge tears them off), 0x200 out of the bending.
// A constraint, 64 bytes: +0 / +4 the edge's particles A, B; +8 / +12 the bending's other two C, D (D < 0: none);
// +16 / +20 a second edge (+16 < 0: none; it takes the first's rest length, and then there is no bending);
// +24 flags (0x1 the edge off, 0x2 the second edge off, 0x4 the bending off); +32 the edge's rest length, +36 C and
// D's rest distance, +40 the bending's rest value (the midpoints' distance or the angle).
//
// Assumed of the game's data, as the solver's own code is written: the particles' address and the constraints'
// bounds are the solver's fields (no particle store reaches them), so they are read once here where the recompiled
// code reads them again after its stores; the same for the flags at +168 and the form at +208.

#include <arm_neon.h>

#include <cstdint>
#include <cstring>

#include <rex/ppc.h>
#include <rex/ppc/estimates.h>
#include <rex/ppc/vmx_fp.h>

namespace mf2::cloth {

using F4 = float32x4_t;
using U4 = uint32x4_t;

// ---- guest memory (big-endian; a vector's guest word i is lane i here) ----
inline uint32_t LU(const uint8_t *base, uint32_t ea) {
  uint32_t u;
  std::memcpy(&u, base + ea, 4);
  return __builtin_bswap32(u);
}
inline void Card(uint8_t *base, uint32_t ea) { base[ea >> 12] = 0; }  // the store card (REX_CARD)
// stw (REX_STORE_U32_C)
inline void SU(uint8_t *base, uint32_t ea, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + ea, &v, 4);
  Card(base, ea);
}
// lvx: the 16 bytes at the address rounded down to 16.
inline F4 LV(const uint8_t *base, uint32_t ea) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(base + (ea & ~0xFu)))); }
// lvlx: the bytes from the address to the end of its 16-byte block, then zeros.
inline F4 LVL(const uint8_t *base, uint32_t ea) {
  const uint32_t k = ea & 15;
  if (k == 0) [[likely]]
    return LV(base, ea);
  alignas(16) uint8_t b[16] = {};
  std::memcpy(b, base + ea, 16 - k);
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(b)));
}
// vsldoi128 v, v, v, 12 and stvrx128 at p + 12: the rotated vector's last (p + 12) & 15 bytes, to its block's start
// up to p + 12. A particle on 16 bytes: its x, y, z to +0..+11, the inverse mass at +12 kept.
inline void StoreXyz(uint8_t *base, uint32_t p, F4 v) {
  const uint32_t ea = p + 12, k = ea & 15;
  if (k == 0)
    return;
  alignas(16) uint8_t img[16];  // the vector's bytes in guest order
  vst1q_u8(img, vrev32q_u8(vreinterpretq_u8_f32(v)));
  if (k == 12) [[likely]] {
    std::memcpy(base + p, img, 12);
  } else {
    for (uint32_t j = 0; j < k; ++j) base[ea - k + j] = img[(16 - k + j + 12) & 15];
  }
  Card(base, ea - 1);  // one block: one page
}

// ---- the vector unit's operations ----
inline U4 Bits(F4 v) { return vreinterpretq_u32_f32(v); }
inline F4 Flt(U4 v) { return vreinterpretq_f32_u32(v); }
inline F4 And(F4 v, U4 m) { return Flt(vandq_u32(Bits(v), m)); }
inline F4 AndNot(F4 v, U4 m) { return Flt(vbicq_u32(Bits(v), m)); }  // vandc: v & ~m
inline F4 Or(F4 a, F4 b) { return Flt(vorrq_u32(Bits(a), Bits(b))); }
// vsel: mask ? b : a, bit by bit.
inline F4 Sel(F4 a, F4 b, U4 mask) { return vbslq_f32(mask, b, a); }
template <int k> inline F4 Splat(F4 v) { return vdupq_laneq_f32(v, k); }
// vpermwi 99 (y, z, x, w) and 135 (z, x, y, w): a cross product's two halves.
inline F4 Yzx(F4 v) { return __builtin_shufflevector(v, v, 1, 2, 0, 3); }
inline F4 Zxy(F4 v) { return __builtin_shufflevector(v, v, 2, 0, 1, 3); }
// vmaddfp a, b, c: a * b + c, fused (rex::ppc::vmx_madd_ps).
inline F4 Madd(F4 a, F4 b, F4 c) { return vfmaq_f32(c, a, b); }
// vnmsubfp a, b, c: -(a * b - c), fused; a NaN not negated, c negated only where it is not NaN
// (rex::ppc::vmx_nmsub_ps).
inline F4 Nmsub(F4 a, F4 b, F4 c) {
  const F4 nc = vbslq_f32(vceqq_f32(c, c), vnegq_f32(c), c);
  const F4 t = vfmaq_f32(nc, a, b);
  return vbslq_f32(vceqq_f32(t, t), vnegq_f32(t), t);
}
// vmsum3fp: the products of x, y, z in double, summed (x + z) + y, cut to a float toward zero, splat
// (rex::ppc::vmx_dot3_ps).
inline F4 Dot3(F4 a, F4 b) {
  const float64x2_t xy = vmulq_f64(vcvt_f64_f32(vget_low_f32(a)), vcvt_f64_f32(vget_low_f32(b)));
  const float64x2_t zw = vmulq_f64(vcvt_high_f64_f32(a), vcvt_high_f64_f32(b));
  return vdupq_n_f32(rex::ppc::vmx_dot_sum((vgetq_lane_f64(xy, 0) + vgetq_lane_f64(zw, 0)) + vgetq_lane_f64(xy, 1)));
}
// vrsqrtefp (rex::ppc::vmx_rsqrte_ps).
inline F4 Rsqrte(F4 x) { return rex::ppc::vmx_to_neon(rex::ppc::vmx_rsqrte_ps(rex::ppc::vmx_from_neon(x))); }
// vrefp, vlogefp, vexptefp of a splat (every lane the same): lane 0's estimate, splat.
inline F4 FromBits(uint32_t u) { return Flt(vdupq_n_u32(u)); }
inline F4 ReSplat(F4 x) { return FromBits(rex::ppc::hw_est::EstimateReciprocal(vgetq_lane_u32(Bits(x), 0))); }
inline F4 LogeSplat(F4 x) { return FromBits(rex::ppc::hw_est::EstimateLog2(vgetq_lane_u32(Bits(x), 0))); }
inline F4 ExpteSplat(F4 x) { return FromBits(rex::ppc::hw_est::EstimatePow2(vgetq_lane_u32(Bits(x), 0))); }

// ---- the solver's constants ----
struct Consts {
  F4 zero, one, half;
  U4 sign;          // 0x80000000
  F4 tear;          // lvlx of +124: the tear factor in word 0
  F4 k_stretch;     // the per-pass stiffnesses, splat
  F4 k_bend;
  F4 min_diff;      // 0x880C3610: 2^-23, the least length difference an edge corrects
  F4 mid_scale;     // 0x880C6F90: 0.5 (the midpoints)
  F4 cos_min;       // 0x880C6AC0: -1, the cosine's lower bound
  F4 qsum_min;      // 0x880C6910: 1e-6, the least sum of the gradients' squares the bending acts on
  F4 acos_one;      // 0x880C35F0: 1 + 2^-23
  F4 acos_a, acos_b, acos_c, acos_d;  // 0x88001C70, 0x88001C60, 0x88001C80, 0x88001C90 (pi, 2pi, 1/pi, 1/2pi)
};

// ---- the per-pass stiffness (the prologue) ----
// The game's pow works on whole vectors, every operation lane by lane, and the pass reads word 0 of the result: done
// here on word 0's values, splat.
struct PowTables {
  F4 log_a[4], log_b[4];  // 0x88093900, 0x880938F0: log2(1 + u) / u in two halves
  F4 exp_a[4], exp_b[4];  // 0x880938E0, 0x880938D0: 1 / 2^f in two halves (exp_a[0] = 1)
};
struct PowExponent {  // r = 1 / n and what the pow needs of it
  F4 r;
  U4 r_zero, r_neg, r_int, odd_sign;  // odd_sign: (int(r) & 1) << 31
};

// 1 - pow(1 - k, r): k word 0 of lvlx at ea (sub_88F5A3F8's prologue, once for each stiffness).
inline F4 PerPassStiffness(const uint8_t *base, uint32_t ea, const PowExponent &e, const PowTables &t, const Consts &c) {
  const U4 exp_mask = vdupq_n_u32(0xFF800000u), qnan = vdupq_n_u32(0x7FC00000u);
  const F4 k = vdupq_laneq_f32(LVL(base, ea), 0);
  const F4 x = vsubq_f32(c.one, k);
  const F4 ax = AndNot(x, c.sign);
  const U4 x_zero = vceqq_f32(x, c.zero), x_neg = vcgtq_f32(c.zero, x);
  const F4 sgn = And(And(x, c.sign), e.odd_sign);  // the result's sign: x's, for an odd integer r
  // log2 |x| / n: the exponent (floor of the estimate) and a polynomial in the mantissa
  const F4 lg = LogeSplat(ax);
  const F4 u = vsubq_f32(Sel(ax, c.one, exp_mask), c.one);
  const F4 fl = vrndmq_f32(lg);
  const F4 u2 = vmulq_f32(u, u);
  F4 a = Madd(u, t.log_a[1], t.log_a[0]);
  F4 b = Madd(u, t.log_b[1], t.log_b[0]);
  const F4 um = vmulq_f32(u, e.r), fr = vmulq_f32(fl, e.r);
  const F4 u3 = vmulq_f32(u, u2);
  a = Madd(u2, t.log_a[2], a);
  b = Madd(u2, t.log_b[2], b);
  const F4 u4 = vmulq_f32(u2, u2);
  a = Madd(u3, t.log_a[3], a);
  b = Madd(u3, t.log_b[3], b);
  const F4 y = Madd(um, Madd(u4, b, a), fr);
  // 2^y: the estimate of 2^floor(y) over a polynomial in the fraction, through its reciprocal (two Newton steps)
  const F4 fy = vrndmq_f32(y);
  const F4 f = vsubq_f32(y, fy);
  const F4 p2 = ExpteSplat(fy);
  const F4 f2 = vmulq_f32(f, f);
  a = Madd(f, t.exp_a[1], t.exp_a[0]);
  b = Madd(f, t.exp_b[1], t.exp_b[0]);
  const F4 f3 = vmulq_f32(f, f2);
  a = Madd(f2, t.exp_a[2], a);
  b = Madd(f2, t.exp_b[2], b);
  const F4 f4 = vmulq_f32(f2, f2);
  a = Madd(f3, t.exp_a[3], a);
  b = Madd(f3, t.exp_b[3], b);
  const F4 q = Madd(f4, b, a);
  const F4 y0 = ReSplat(q);
  const F4 y1 = Madd(y0, Nmsub(q, y0, t.exp_a[0]), y0);
  const F4 y2 = Madd(y1, Nmsub(q, y1, t.exp_a[0]), y1);
  const F4 pw = Or(vmulq_f32(p2, Sel(y0, y2, vceqq_f32(y1, y1))), sgn);
  // 0^r: a zero of the sign (r > 0) or a NaN; x^0: 1; a negative x to a fraction: the zero / NaN branch too
  const F4 zero_case = Sel(Sel(Flt(qnan), sgn, vbicq_u32(x_zero, e.r_neg)), c.one, e.r_zero);
  const U4 special = vorrq_u32(vbicq_u32(x_neg, e.r_int), vorrq_u32(x_zero, e.r_zero));
  return vsubq_f32(c.one, Sel(pw, zero_case, special));
}

// ---- the constraints ----
// The inverse mass of the particle at p, splat: +12, or the fixed particles' 0.
inline F4 InvMass(const uint8_t *base, uint32_t p) {
  return FromBits((LU(base, p + 28) & 0x802u) ? 0u : LU(base, p + 12));
}

// A distance constraint between a and b (inverse masses wa, wb, splat): their difference's length to the rest length
// (word 0 of rest), when it is off by at least min_diff, times the stiffness k. len: the length, for the tear test.
inline void Distance(F4 &a, F4 &b, F4 wa, F4 wb, F4 rest, F4 k, const Consts &c, F4 &len) {
  const F4 d = vsubq_f32(b, a);
  const F4 wsum = vaddq_f32(wa, wb);
  const F4 len2 = Dot3(d, d);
  const F4 inv_wsum = And(ReSplat(wsum), vmvnq_u32(vceqq_f32(wsum, c.zero)));
  const F4 rs = Rsqrte(len2);
  const U4 len_ok = vmvnq_u32(vceqq_f32(len2, c.zero));
  len = And(vmulq_f32(len2, rs), len_ok);
  const F4 n = And(vmulq_f32(d, rs), len_ok);
  const F4 diff = vsubq_f32(len, rest);
  const F4 corrected = And(diff, vcgeq_f32(AndNot(diff, c.sign), c.min_diff));
  const F4 corr = vmulq_f32(n, vmulq_f32(inv_wsum, Splat<0>(vmulq_f32(corrected, k))));
  const F4 db = vmulq_f32(wb, corr);
  a = Madd(wa, corr, a);
  b = vsubq_f32(b, db);
}

// sub_88F5A238: acos(x), x splat (the cosine, already within [-1, 1]).
inline F4 Acos(F4 x, const Consts &c) {
  const F4 x2 = vmulq_f32(x, x);
  const F4 ax = AndNot(x, c.sign);
  const F4 w = vsubq_f32(c.acos_one, ax);
  const F4 xs = Nmsub(ax, x, x);
  const F4 p3 = Madd(Splat<3>(c.acos_b), ax, Splat<3>(c.acos_a));
  const F4 ax3 = vmulq_f32(x2, ax);
  const F4 p2 = Madd(Splat<2>(c.acos_b), ax, Splat<2>(c.acos_a));
  const F4 p1 = Madd(Splat<1>(c.acos_b), ax, Splat<1>(c.acos_a));
  const F4 p0 = Madd(Splat<0>(c.acos_b), ax, Splat<0>(c.acos_a));
  const F4 rs = Rsqrte(w);
  const F4 wh = vmulq_f32(w, c.half);
  const F4 half_pi = vmulq_f32(Splat<0>(c.acos_d), c.half);
  const F4 q3 = Madd(p3, ax, Splat<3>(c.acos_c));
  const F4 q2 = Madd(p2, ax, Splat<2>(c.acos_c));
  const F4 q1 = Madd(p1, ax, Splat<1>(c.acos_c));
  const F4 q0 = Madd(p0, ax, Splat<0>(c.acos_c));
  const F4 rs2 = vmulq_f32(rs, rs);
  const F4 poly_x = Madd(q2, ax3, q3);
  const F4 poly_s = Madd(q0, ax3, q1);
  const F4 nr = Nmsub(wh, rs2, c.half);
  const F4 t = vmulq_f32(x, poly_x);
  const F4 s = vmulq_f32(xs, poly_s);
  const F4 rs1 = Madd(rs, nr, rs);
  return vsubq_f32(half_pi, Madd(s, rs1, t));
}

// A record's four particles and their inverse masses.
struct Quad {
  F4 a, b, c, d;
  F4 wa, wb, wc, wd;
};

// Orthogonal bending, form 0: the distance between the midpoints of A B and C D (the half difference) to its rest
// value at +40.
inline void Midpoints(Quad &q, uint8_t *base, uint32_t rec, const Consts &c) {
  const F4 cd = vaddq_f32(q.c, q.d);
  const F4 ab = vaddq_f32(q.a, q.b);
  const F4 rest = LVL(base, rec + 40);
  const F4 wsum = vaddq_f32(q.wa, vaddq_f32(q.wb, vaddq_f32(q.wc, q.wd)));
  const F4 d = vmulq_f32(vsubq_f32(ab, cd), c.mid_scale);
  const F4 len2 = Dot3(d, d);
  const F4 inv_wsum = And(ReSplat(wsum), vmvnq_u32(vceqq_f32(wsum, c.zero)));
  // 1 / sqrt(len2): the estimate and one Newton step
  const F4 y0 = Rsqrte(len2);
  const F4 xh = vmulq_f32(len2, c.half);
  const U4 len_ok = vmvnq_u32(vceqq_f32(len2, c.zero));
  const F4 y1 = Madd(y0, Nmsub(xh, vmulq_f32(y0, y0), c.half), y0);
  const F4 len_raw = vmulq_f32(len2, y1);
  const F4 inv_len = And(y1, len_ok);
  const F4 len = And(len_raw, len_ok);
  const F4 corr =
      vmulq_f32(vmulq_f32(vmulq_f32(vmulq_f32(d, vsubq_f32(len, rest)), inv_len), c.k_bend), inv_wsum);
  const F4 ca = vmulq_f32(corr, q.wa), cb = vmulq_f32(corr, q.wb);
  q.c = Madd(corr, q.wc, q.c);
  q.d = Madd(q.wd, corr, q.d);
  q.a = vsubq_f32(q.a, ca);
  q.b = vsubq_f32(q.b, cb);
}

// Orthogonal bending, form 1: the dihedral angle between the triangles A B C and A B D (Position Based Dynamics'
// bending constraint) to its rest angle at +40. e1 = B - A, e2 = C - A, e3 = D - A; n1, n2 the two normals; d their
// cosine; q1..q4 the gradients; each particle moves by w_i * sqrt(1 - d^2) (acos d - rest) / sum |q_j|^2 * q_i, here
// times the stiffness and 1 / sum w_j, and only along the components where neither normal is zero.
inline void Dihedral(Quad &q, uint8_t *base, uint32_t rec, const Consts &c) {
  const F4 e1 = vsubq_f32(q.b, q.a), e2 = vsubq_f32(q.c, q.a), e3 = vsubq_f32(q.d, q.a);
  const F4 e1_yzx = Yzx(e1), e2_zxy = Zxy(e2), e3_zxy = Zxy(e3), e1_zxy = Zxy(e1), e2_yzx = Yzx(e2), e3_yzx = Yzx(e3);
  const F4 wsum = vaddq_f32(q.wa, vaddq_f32(q.wb, vaddq_f32(q.wc, q.wd)));
  // n1 = e1 x e2, n2 = e1 x e3, and their reciprocal lengths (one Newton step each)
  const F4 n1 = Nmsub(e1_zxy, e2_yzx, vmulq_f32(e1_yzx, e2_zxy));
  const F4 n2 = Nmsub(e1_zxy, e3_yzx, vmulq_f32(e1_yzx, e3_zxy));
  const U4 wsum_zero = vceqq_f32(wsum, c.zero);
  const F4 l1sq = Dot3(n1, n1);
  const U4 n1_zero = vceqq_f32(n1, c.zero);
  const F4 l2sq = Dot3(n2, n2);
  const U4 n2_zero = vceqq_f32(n2, c.zero);
  const F4 r1 = Rsqrte(l1sq), r2 = Rsqrte(l2sq);
  const F4 h1 = vmulq_f32(l1sq, c.half), h2 = vmulq_f32(l2sq, c.half);
  const U4 l1_ok = vmvnq_u32(vceqq_f32(l1sq, c.zero)), l2_ok = vmvnq_u32(vceqq_f32(l2sq, c.zero));
  const F4 e1n = Nmsub(h1, vmulq_f32(r1, r1), c.half);
  const F4 e2n = Nmsub(h2, vmulq_f32(r2, r2), c.half);
  const F4 il1 = And(Madd(r1, e1n, r1), l1_ok);  // vand128 l1_ok, r1: the operands' order is a bit AND's
  const F4 il2 = And(Madd(r2, e2n, r2), l2_ok);
  const F4 u1 = vmulq_f32(n1, il1), u2 = vmulq_f32(n2, il2);
  const F4 il1s = Splat<0>(il1), il2s = Splat<0>(il2);
  const F4 u1_yzx = Yzx(u1), u2_zxy = Zxy(u2), u1_zxy = Zxy(u1), u2_yzx = Yzx(u2);
  const F4 cosv = Dot3(u1, u2);
  // the cross products of the gradients
  const F4 m5 = vmulq_f32(u1_yzx, e1_zxy), m6 = vmulq_f32(e1_yzx, u2_zxy), m28 = vmulq_f32(u1_yzx, e2_zxy);
  const F4 m7 = vmulq_f32(u2_yzx, e1_zxy), m2 = vmulq_f32(e1_yzx, u1_zxy), m29 = vmulq_f32(e2_yzx, u2_zxy);
  const F4 m30 = vmulq_f32(u2_yzx, e3_zxy);
  const F4 u1xe1 = Nmsub(u1_zxy, e1_yzx, m5);
  const F4 e1xu2 = Nmsub(e1_zxy, u2_yzx, m6);
  const F4 u2xe1 = Nmsub(u2_zxy, e1_yzx, m7);
  const F4 d = Splat<0>(vminq_f32(c.one, vmaxq_f32(c.cos_min, cosv)));  // vmaxfp / vminfp: FMAX / FMIN
  const F4 g3 = Madd(u1xe1, d, e1xu2);
  const F4 u1xe2 = Nmsub(u1_zxy, e2_yzx, m28);
  const F4 q3 = vmulq_f32(g3, il1s);
  const F4 m31 = vmulq_f32(e3_yzx, u1_zxy);
  const F4 e2xu2 = Nmsub(e2_zxy, u2_yzx, m29);
  const F4 dd = vmulq_f32(d, d);
  const F4 q3sq = Dot3(q3, q3);
  const F4 u2xe3 = Nmsub(u2_zxy, e3_yzx, m30);
  const F4 e3xu1 = Nmsub(e3_zxy, u1_yzx, m31);
  const F4 g2a = Madd(u1xe2, d, e2xu2);
  const F4 e1xu1 = Nmsub(e1_zxy, u1_yzx, m2);
  const F4 s2 = vsubq_f32(c.one, dd);  // sin^2
  const F4 g2b = Madd(u2xe3, d, e3xu1);
  const F4 t44 = vmulq_f32(g2a, il1s);
  const F4 g4 = Madd(u2xe1, d, e1xu1);
  const F4 rs = Rsqrte(s2);
  const F4 hs = vmulq_f32(s2, c.half);
  const F4 t43 = vmulq_f32(g2b, il2s);
  const F4 q4 = vmulq_f32(g4, il2s);
  const F4 q2 = vsubq_f32(vsubq_f32(c.zero, t44), t43);
  const F4 q4sq = Dot3(q4, q4);
  const F4 en = Nmsub(hs, vmulq_f32(rs, rs), c.half);
  const F4 q2sq = Dot3(q2, q2);
  const F4 rs1 = Madd(rs, en, rs);
  const F4 q1 = vsubq_f32(vsubq_f32(vsubq_f32(c.zero, q2), q3), q4);
  // sin = sqrt(1 - d^2) as s2 * rsqrt; s2 itself where exactly one of the estimate and its Newton term is NaN (s2 = 0)
  const F4 sin = Sel(vmulq_f32(s2, rs1), s2, veorq_u32(vceqq_f32(en, en), vceqq_f32(rs, rs)));
  const F4 qsum = vaddq_f32(Dot3(q1, q1), vaddq_f32(q2sq, vaddq_f32(q3sq, q4sq)));
  // 1 / qsum: the estimate and two Newton steps
  const F4 y0 = ReSplat(qsum);
  const F4 y1 = Madd(y0, Nmsub(qsum, y0, c.one), y0);
  const F4 y2 = Madd(y1, Nmsub(qsum, y1, c.one), y1);
  const F4 inv_qsum = Sel(y0, y2, vceqq_f32(y1, y1));
  const F4 angle = Acos(d, c);
  const F4 rest = LVL(base, rec + 40);
  const F4 sin_q = vmulq_f32(sin, inv_qsum);
  const F4 dang = vsubq_f32(angle, rest);
  const F4 inv_w = And(ReSplat(wsum), vmvnq_u32(wsum_zero));
  const U4 mask = vandq_u32(vcgeq_f32(qsum, c.qsum_min), vbicq_u32(vmvnq_u32(n1_zero), n2_zero));
  const F4 s = vmulq_f32(inv_w, vmulq_f32(c.k_bend, vmulq_f32(Splat<0>(dang), sin_q)));
  const F4 fa = vmulq_f32(s, q.wa), fb = vmulq_f32(s, q.wb), fc = vmulq_f32(s, q.wc), fd = vmulq_f32(s, q.wd);
  q.a = vsubq_f32(q.a, And(vmulq_f32(q1, fa), mask));
  q.b = vsubq_f32(q.b, And(vmulq_f32(q2, fb), mask));
  q.c = vsubq_f32(q.c, And(vmulq_f32(q3, fc), mask));
  q.d = vsubq_f32(q.d, And(vmulq_f32(q4, fd), mask));
}

// The tear test's flags: a particle attached (0x1) and tearable (0x100).
inline bool Tears(uint32_t flags) { return (flags & 1u) && (flags & 0x100u); }

// sub_88F5A3F8(solver r3).
inline void SolveConstraints(PPCContext &ctx, uint8_t *base) {
  const uint32_t self = ctx.r3.u32;
  Consts c;
  c.zero = vdupq_n_f32(0.0f);
  c.one = FromBits(0x3F800000u);
  c.half = vcvtq_n_f32_s32(vdupq_n_s32(1), 1);
  c.sign = vdupq_n_u32(0x80000000u);
  c.tear = LVL(base, self + 124);
  // r = 1 / n (the reciprocal estimate and two Newton steps), 1 with no iterations
  PowExponent e;
  e.r = c.one;
  if (const uint32_t n = LU(base, self + 128); n != 0) {
    const F4 nf = vcvtq_f32_u32(vdupq_n_u32(n));
    const F4 y0 = ReSplat(nf);
    const F4 y1 = Madd(y0, Nmsub(nf, y0, c.one), y0);
    const F4 y2 = Madd(y1, Nmsub(nf, y1, c.one), y1);
    e.r = vmulq_f32(c.one, Sel(y0, y2, vceqq_f32(y1, y1)));
  }
  e.r_zero = vceqq_f32(e.r, c.zero);
  e.r_neg = vcgtq_f32(c.zero, e.r);
  e.r_int = vceqq_f32(e.r, vrndq_f32(e.r));
  e.odd_sign = vshlq_n_u32(vandq_u32(vreinterpretq_u32_s32(vcvtq_s32_f32(e.r)), vdupq_n_u32(1)), 31);
  PowTables t;
  {
    const F4 la = LV(base, 0x88093900u), lb = LV(base, 0x880938F0u), xa = LV(base, 0x880938E0u),
             xb = LV(base, 0x880938D0u);
    t.log_a[0] = Splat<0>(la), t.log_a[1] = Splat<1>(la), t.log_a[2] = Splat<2>(la), t.log_a[3] = Splat<3>(la);
    t.log_b[0] = Splat<0>(lb), t.log_b[1] = Splat<1>(lb), t.log_b[2] = Splat<2>(lb), t.log_b[3] = Splat<3>(lb);
    t.exp_a[0] = Splat<0>(xa), t.exp_a[1] = Splat<1>(xa), t.exp_a[2] = Splat<2>(xa), t.exp_a[3] = Splat<3>(xa);
    t.exp_b[0] = Splat<0>(xb), t.exp_b[1] = Splat<1>(xb), t.exp_b[2] = Splat<2>(xb), t.exp_b[3] = Splat<3>(xb);
  }
  c.k_stretch = PerPassStiffness(base, self + 76, e, t, c);
  c.k_bend = PerPassStiffness(base, self + 80, e, t, c);
  const uint32_t first = LU(base, self + 0x21680), end = LU(base, self + 0x21684);
  const int32_t count = int32_t(end - first) >> 6;
  if (count == 0)
    return;
  c.min_diff = LV(base, 0x880C3610u);
  c.mid_scale = LV(base, 0x880C6F90u);
  c.cos_min = LV(base, 0x880C6AC0u);
  c.qsum_min = LV(base, 0x880C6910u);
  c.acos_one = LV(base, 0x880C35F0u);
  c.acos_a = LV(base, 0x88001C70u);
  c.acos_b = LV(base, 0x88001C60u);
  c.acos_c = LV(base, 0x88001C80u);
  c.acos_d = LV(base, 0x88001C90u);
  const uint32_t table = LU(base, self + 0x2161C);
  const uint32_t cloth_flags = LU(base, self + 168), ortho_form = LU(base, self + 208);
  uint32_t left = uint32_t(count);
  for (uint32_t rec = first;; rec += 64) {
    const uint32_t pa = table + (LU(base, rec + 0) << 5), pb = table + (LU(base, rec + 4) << 5);
    const uint32_t ic = LU(base, rec + 8), id = LU(base, rec + 12);
    const uint32_t j0 = LU(base, rec + 16), j1 = LU(base, rec + 20);
    const uint32_t flags = LU(base, rec + 24);
    Quad q;
    q.a = LV(base, pa);
    q.b = LV(base, pb);
    q.wa = InvMass(base, pa);
    q.wb = InvMass(base, pb);
    // the edge A B, and the tear test: longer than the tear factor's times the rest length (in every word: the
    // recompiled code's vcmpgtfp. tests all four)
    if (!(flags & 1u)) {
      const F4 rest = LVL(base, rec + 32);
      const F4 tear_len = vmulq_f32(c.tear, rest);
      F4 len;
      Distance(q.a, q.b, q.wa, q.wb, rest, c.k_stretch, c, len);
      if (vminvq_u32(vcgtq_f32(len, tear_len)) != 0) {
        const uint32_t fa = LU(base, pa + 28);
        const bool tear_a = Tears(fa);
        const bool tear_b = Tears(LU(base, pb + 28));
        if (tear_a) {
          SU(base, pa + 28, fa & ~0x103u);
          SU(base, pa + 16, 0);
        }
        if (tear_b) {
          SU(base, pb + 28, LU(base, pb + 28) & ~0x103u);
          SU(base, pb + 16, 0);
        }
      }
    }
    StoreXyz(base, pa, q.a);
    StoreXyz(base, pb, q.b);
    if (int32_t(j0) >= 0) {
      // the second edge, with the first's rest length
      const uint32_t p0 = table + (j0 << 5), p1 = table + (j1 << 5);
      F4 v0 = LV(base, p0), v1 = LV(base, p1);
      const F4 w0 = InvMass(base, p0), w1 = InvMass(base, p1);
      if (!(flags & 2u)) {
        F4 len;
        Distance(v0, v1, w0, w1, LVL(base, rec + 32), c.k_stretch, c, len);
      }
      StoreXyz(base, p0, v0);
      StoreXyz(base, p1, v1);
    } else if ((cloth_flags & 0x40u) && int32_t(id) >= 0 && !(flags & 4u) && !(LU(base, pa + 28) & 0x200u) &&
               !(LU(base, pb + 28) & 0x200u) && !(LU(base, table + (ic << 5) + 28) & 0x200u) &&
               !(LU(base, table + (id << 5) + 28) & 0x200u)) {
      // the bending: A and B as the edge left them, C and D from memory
      const uint32_t pc = table + (ic << 5), pd = table + (id << 5);
      q.d = LV(base, pd);
      q.c = LV(base, pc);
      q.wc = InvMass(base, pc);
      q.wd = InvMass(base, pd);
      const bool ortho = cloth_flags & 0x80u;
      if (ortho_form != 1 || !ortho) {  // C D's distance (all but the dihedral form)
        F4 len;
        Distance(q.c, q.d, q.wc, q.wd, LVL(base, rec + 36), c.k_bend, c, len);
        StoreXyz(base, pc, q.c);
        StoreXyz(base, pd, q.d);
      }
      if (ortho && ortho_form <= 1) {
        if (ortho_form == 0)
          Midpoints(q, base, rec, c);
        else
          Dihedral(q, base, rec, c);
        StoreXyz(base, pa, q.a);
        StoreXyz(base, pb, q.b);
        StoreXyz(base, pc, q.c);
        StoreXyz(base, pd, q.d);
      }
    }
    if (--left == 0)
      break;
  }
}

}  // namespace mf2::cloth

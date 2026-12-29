// tabletennis-nx (2026-12-27): the vector layer of the hand-written natives (natives/n_<ID>.h).
//
// f4 holds four floats in GUEST order: lane k is the guest's word k (x = lane 0), unlike the machine copies, whose lanes
// are reversed. One byte reversal per load or store (vrev32q), and structure-of-arrays code needs no other shuffles.
//
// Exactness. Every function here gives, lane by lane, the bits of the VMX instruction it names in the game's recompiled code,
// on both hosts: the estimates (rcp, rsqrt) and the fused multiply-adds are the recompiler's own REX_* forms. What is
// left to the native: the ORDER and the ROUNDING STEPS of the original (a * b + c in one madd stays one madd; a dot product
// sums in dot3's order). NaN payloads may differ where two NaNs meet; nothing else may.
#pragma once

namespace tt::native {

using f4 = simde__m128;
using i4 = simde__m128i;

#define TT_INLINE [[gnu::always_inline]] inline

// ---- guest memory ---------------------------------------------------------------------------------------------------
TT_INLINE uint8_t* at(uint8_t* base, uint32_t ea) { return ::banjo::hot::Raw(base, ea); }
TT_INLINE uint32_t ld32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return __builtin_bswap32(v);
}
TT_INLINE uint32_t ld16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}
TT_INLINE float ldf(const uint8_t* p) { return std::bit_cast<float>(ld32(p)); }
TT_INLINE void st32(uint8_t* p, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}
TT_INLINE void st16(uint8_t* p, uint32_t v) {
  const uint16_t w = __builtin_bswap16(uint16_t(v));
  std::memcpy(p, &w, 2);
}
TT_INLINE void stf(uint8_t* p, float v) { st32(p, std::bit_cast<uint32_t>(v)); }

// Guest stores must mark their pages' cards (the GPU's buffer tracking): once for a whole range, not once a store.
// n == 0 marks nothing. Not needed for the native's own stack frame.
TT_INLINE void card(uint8_t* base, uint32_t ea, uint32_t n) { ::banjo::hot::Card(base, ea, n); }

#if defined(__aarch64__)
TT_INLINE f4 swap(f4 v) { return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v))))); }
// Four big-endian floats, any alignment.
TT_INLINE f4 ld(const uint8_t* p) { return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)))); }
TT_INLINE void st(uint8_t* p, f4 v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v)))); }
// The same without the byte reversal (a copy, or bits only).
TT_INLINE f4 ldraw(const uint8_t* p) { return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vld1q_u8(p))); }
TT_INLINE void straw(uint8_t* p, f4 v) { vst1q_u8(p, vreinterpretq_u8_f32(simde__m128_to_neon_f32(v))); }
TT_INLINE void prefetch(const uint8_t* p) { __builtin_prefetch(p, 0, 3); }
#else
TT_INLINE f4 swap(f4 v) {
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(simde_mm_castps_si128(v), simde_mm_set_epi8(12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3)));
}
TT_INLINE f4 ldraw(const uint8_t* p) { return simde_mm_loadu_ps(reinterpret_cast<const float*>(p)); }
TT_INLINE void straw(uint8_t* p, f4 v) { simde_mm_storeu_ps(reinterpret_cast<float*>(p), v); }
TT_INLINE f4 ld(const uint8_t* p) { return swap(ldraw(p)); }
TT_INLINE void st(uint8_t* p, f4 v) { straw(p, swap(v)); }
TT_INLINE void prefetch(const uint8_t*) {}
#endif

// ---- arithmetic: vaddfp, vsubfp, vmulfp, vmaddfp, vnmsubfp, vrefp, vrsqrtefp, vmaxfp, vminfp ------------------------------
TT_INLINE f4 splat(float v) { return simde_mm_set1_ps(v); }
TT_INLINE f4 make(float x, float y, float z, float w) { return simde_mm_setr_ps(x, y, z, w); }
TT_INLINE f4 zero() { return simde_mm_setzero_ps(); }
TT_INLINE f4 add(f4 a, f4 b) { return simde_mm_add_ps(a, b); }
TT_INLINE f4 sub(f4 a, f4 b) { return simde_mm_sub_ps(a, b); }
TT_INLINE f4 mul(f4 a, f4 b) { return simde_mm_mul_ps(a, b); }
TT_INLINE f4 madd(f4 a, f4 b, f4 c) { return REX_VMADDFP(a, b, c); }    // a * b + c, one rounding
TT_INLINE f4 nmsub(f4 a, f4 b, f4 c) { return REX_VNMSUBFP(a, b, c); }  // -(a * b - c), one rounding
TT_INLINE f4 rcp(f4 a) { return REX_VREFP(a); }
TT_INLINE f4 rsqrt(f4 a) { return REX_VRSQRTEFP(a); }
TT_INLINE f4 max(f4 a, f4 b) { return rex::ppc::VMaxFp(a, b); }
TT_INLINE f4 min(f4 a, f4 b) { return rex::ppc::VMinFp(a, b); }

// ---- comparisons (a lane of ones or zeros) and bits ------------------------------------------------------------------------
TT_INLINE f4 gt(f4 a, f4 b) { return simde_mm_cmpgt_ps(a, b); }
TT_INLINE f4 ge(f4 a, f4 b) { return simde_mm_cmpge_ps(a, b); }
TT_INLINE f4 eq(f4 a, f4 b) { return simde_mm_cmpeq_ps(a, b); }
TT_INLINE f4 band(f4 a, f4 b) { return simde_mm_and_ps(a, b); }
TT_INLINE f4 bor(f4 a, f4 b) { return simde_mm_or_ps(a, b); }
TT_INLINE f4 bxor(f4 a, f4 b) { return simde_mm_xor_ps(a, b); }
TT_INLINE f4 bandn(f4 a, f4 b) { return simde_mm_andnot_ps(b, a); }  // vandc: a & ~b
#if defined(__aarch64__)
// mask ? a : b, bit by bit (vsel vD, b, a, mask).
TT_INLINE f4 sel(f4 mask, f4 a, f4 b) {
  return simde__m128_from_neon_f32(vbslq_f32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(mask)), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b)));
}
// Every / any lane of a comparison's mask.
// all, any: of a comparison's mask, whole words set or clear (the PC looks at each word's top bit alone, ARM at all of it).
TT_INLINE bool all(f4 m) { return vminvq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(m))) != 0; }
TT_INLINE bool any(f4 m) { return vmaxvq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(m))) != 0; }
// Bit k = lane k of a comparison's mask.
TT_INLINE uint32_t bits(f4 m) {
  const uint32x4_t w = {1u, 2u, 4u, 8u};
  return vaddvq_u32(vandq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(m)), w));
}
template <int K>
TT_INLINE f4 lane(f4 v) { return simde__m128_from_neon_f32(vdupq_laneq_f32(simde__m128_to_neon_f32(v), K)); }
template <int K>
TT_INLINE float get(f4 v) { return vgetq_lane_f32(simde__m128_to_neon_f32(v), K); }
// a * v.K: one instruction, no splat.
template <int K>
TT_INLINE f4 mulk(f4 a, f4 v) { return simde__m128_from_neon_f32(vmulq_laneq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(v), K)); }
// a * v.K + c, one rounding.
template <int K>
TT_INLINE f4 maddk(f4 a, f4 v, f4 c) {
  return simde__m128_from_neon_f32(vfmaq_laneq_f32(simde__m128_to_neon_f32(c), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(v), K));
}
// The low halves of a and b, the high halves. By name: GCC writes vtrn1q_f64 as ZIP1, the same shuffle, but three operations on
// the A57 where TRN1 is one.
TT_INLINE float32x4_t lows2(float32x4_t a, float32x4_t b) {
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
TT_INLINE float32x4_t highs2(float32x4_t a, float32x4_t b) {
  float32x4_t r;
  __asm__("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
// Four vectors of xyzw to one vector each of x, y, z, w (and back: it is its own inverse). Eight shuffles.
TT_INLINE void transpose(f4& a, f4& b, f4& c, f4& d) {
  const float32x4_t A = simde__m128_to_neon_f32(a), B = simde__m128_to_neon_f32(b), C = simde__m128_to_neon_f32(c), D = simde__m128_to_neon_f32(d);
  const float32x4_t p = vtrn1q_f32(A, B), q = vtrn2q_f32(A, B), r = vtrn1q_f32(C, D), s = vtrn2q_f32(C, D);
  a = simde__m128_from_neon_f32(lows2(p, r));
  b = simde__m128_from_neon_f32(lows2(q, s));
  c = simde__m128_from_neon_f32(highs2(p, r));
  d = simde__m128_from_neon_f32(highs2(q, s));
}
#else
TT_INLINE f4 sel(f4 mask, f4 a, f4 b) { return simde_mm_or_ps(simde_mm_and_ps(mask, a), simde_mm_andnot_ps(mask, b)); }
TT_INLINE bool all(f4 m) { return simde_mm_movemask_ps(m) == 0xF; }
TT_INLINE bool any(f4 m) { return simde_mm_movemask_ps(m) != 0; }
TT_INLINE uint32_t bits(f4 m) { return uint32_t(simde_mm_movemask_ps(m)); }
template <int K>
TT_INLINE f4 lane(f4 v) { return simde_mm_shuffle_ps(v, v, K * 0x55); }
template <int K>
TT_INLINE float get(f4 v) { return simde_mm_cvtss_f32(simde_mm_shuffle_ps(v, v, K)); }
template <int K>
TT_INLINE f4 mulk(f4 a, f4 v) { return mul(a, lane<K>(v)); }
template <int K>
TT_INLINE f4 maddk(f4 a, f4 v, f4 c) { return madd(a, lane<K>(v), c); }
TT_INLINE void transpose(f4& a, f4& b, f4& c, f4& d) {
  const f4 p = simde_mm_unpacklo_ps(a, b), q = simde_mm_unpackhi_ps(a, b), r = simde_mm_unpacklo_ps(c, d), s = simde_mm_unpackhi_ps(c, d);
  a = simde_mm_movelh_ps(p, r), b = simde_mm_movehl_ps(r, p), c = simde_mm_movelh_ps(q, s), d = simde_mm_movehl_ps(s, q);
}
#endif

// vmsum3fp128 on vectors held as one f4 a component: x*x' + y*y' + z*z' with the recompiler's rounding steps,
// (x*x' + y*y') + z*z', no fused operation. (The original adds z*z' to a zero first; the sum is the same but for
// -0 + -0.) vmsum4fp128: (x*x' + y*y') + (z*z' + w*w').
TT_INLINE f4 dot3(f4 ax, f4 ay, f4 az, f4 bx, f4 by, f4 bz) { return add(add(mul(ax, bx), mul(ay, by)), mul(az, bz)); }
TT_INLINE f4 dot4(f4 ax, f4 ay, f4 az, f4 aw, f4 bx, f4 by, f4 bz, f4 bw) {
  return add(add(mul(ax, bx), mul(ay, by)), add(mul(az, bz), mul(aw, bw)));
}

}  // namespace tt::native

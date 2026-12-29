// Shuffles for n_820FB190.h and n_82148778.h, chosen for the Cortex-A57: there trn, ext, rev and dup are one operation each, zip, uzp
// and faddp on whole vectors three, an insert two; every float operation on four lanes is two (llvm-mca's model of the core).
#pragma once

namespace tt::native::turn_a57 {

struct Words {
  f4 x, y, z, w;
};
#if defined(__aarch64__)
TT_INLINE float32x4_t N(f4 v) { return simde__m128_to_neon_f32(v); }
TT_INLINE f4 F(float32x4_t v) { return simde__m128_from_neon_f32(v); }
// (By name: GCC writes zip1 and zip2 for these two, three operations on this core where trn is one.)
TT_INLINE f4 Low(f4 a, f4 b) {  // a0 a1 b0 b1
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return F(r);
}
TT_INLINE f4 High(f4 a, f4 b) {  // a2 a3 b2 b3
  float32x4_t r;
  __asm__("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return F(r);
}
TT_INLINE f4 Evens(f4 a, f4 b) { return F(vtrn1q_f32(N(a), N(b))); }  // a0 b0 a2 b2
TT_INLINE f4 Odds(f4 a, f4 b) { return F(vtrn2q_f32(N(a), N(b))); }   // a1 b1 a3 b3
TT_INLINE f4 FirstToLast(f4 v) { return F(vcopyq_laneq_f32(N(v), 3, N(v), 0)); }                                                          // v0 v1 v2 v0
// Four vectors in a row as one vector a word, bytes as they lie in memory.
TT_INLINE Words RawWords(const uint8_t* p) {
  const uint32x4x4_t v = vld4q_u32(reinterpret_cast<const uint32_t*>(p));
  return {F(vreinterpretq_f32_u32(v.val[0])), F(vreinterpretq_f32_u32(v.val[1])), F(vreinterpretq_f32_u32(v.val[2])), F(vreinterpretq_f32_u32(v.val[3]))};
}
// A comparison's mask as 16 bits a lane, lane 0 lowest.
TT_INLINE uint64_t Lanes(f4 m) { return vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(vreinterpretq_u32_f32(N(m)))), 0); }
#else
TT_INLINE f4 Low(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, 0x44); }
TT_INLINE f4 High(f4 a, f4 b) { return simde_mm_shuffle_ps(a, b, 0xEE); }
TT_INLINE f4 Evens(f4 a, f4 b) { const f4 t = simde_mm_shuffle_ps(a, b, 0x88); return simde_mm_shuffle_ps(t, t, 0xD8); }
TT_INLINE f4 Odds(f4 a, f4 b) { const f4 t = simde_mm_shuffle_ps(a, b, 0xDD); return simde_mm_shuffle_ps(t, t, 0xD8); }
TT_INLINE f4 FirstToLast(f4 v) { return simde_mm_shuffle_ps(v, v, 0x24); }
TT_INLINE Words RawWords(const uint8_t* p) {
  Words v{ldraw(p), ldraw(p + 16), ldraw(p + 32), ldraw(p + 48)};
  transpose(v.x, v.y, v.z, v.w);
  return v;
}
TT_INLINE uint64_t Lanes(f4 m) {
  const i4 v = simde_mm_castps_si128(m);
  return uint64_t(simde_mm_cvtsi128_si64(simde_mm_packs_epi32(v, v)));
}
#endif
// a * b + c rounded once on both machines, for what the game computes with scalar fused steps. (tt_simd.h's madd follows the vector
// unit's instruction, which the PC build splits in two.)
TT_INLINE f4 Fused(f4 a, f4 b, f4 c) {
#if defined(__aarch64__)
  return F(vfmaq_f32(N(c), N(a), N(b)));
#else
  return make(__builtin_fmaf(get<0>(a), get<0>(b), get<0>(c)), __builtin_fmaf(get<1>(a), get<1>(b), get<1>(c)),
              __builtin_fmaf(get<2>(a), get<2>(b), get<2>(c)), __builtin_fmaf(get<3>(a), get<3>(b), get<3>(c)));
#endif
}
TT_INLINE f4 SameBits(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_cmpeq_epi32(simde_mm_castps_si128(a), simde_mm_castps_si128(b))); }

// Four vectors' x, y and z.
struct Columns {
  f4 x, y, z;
};
TT_INLINE Columns Turn(f4 a, f4 b, f4 c, f4 d) {
  const f4 ab = Evens(a, b), cd = Evens(c, d);
  return {Low(ab, cd), Low(Odds(a, b), Odds(c, d)), High(ab, cd)};
}
// x2 + y2 + z2 of four vectors, in the game's order.
TT_INLINE f4 Squares(f4 a, f4 b, f4 c, f4 d) {
  const Columns v = Turn(a, b, c, d);
  return add(add(mul(v.x, v.x), mul(v.y, v.y)), mul(v.z, v.z));
}

}  // namespace tt::native::turn_a57

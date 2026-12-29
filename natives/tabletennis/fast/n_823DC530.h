// sub_823DC530 - cloth (the net): one particle is drawn back towards its place on the mesh, if it hangs too far from it.
//
//   r3 = the cloth, r4 = which of its particles, r5 = the particles' positions (16 bytes each), v1 = the place c on the mesh.
//   Nothing is returned; the particle's x, y, z are written, its w (a tag, a NaN here) stays.
//   Cloth: +12 -> words: particle -> slot of its position.   Four floats a particle, the same number in each:
//   +52 -> R, how far it may be from c for free;   +48 -> B, +56 -> A, how strongly it is drawn back.
//
//     d = p - c,  L2 = |d|^2           L2 < R^2: the particle stays
//     u = d / |d|                      (1 / sqrt from the estimate and one more Newton step; d = 0: u = 0)
//     e = p - (u * R + c)              what is too far
//     p = p - e * min(A / |e| + B, 1)
//
// What the game does with it: the net's particles have R = 0 and A = 0 (all 256 on every page recorded; B is 0 or 1 / 100 or 1). Then
//     L2 < R^2 is never true,  u * R + c is c,  e is d,  A / |e| is 0:      p = p - d * min(B, 1)
// and none of the two square roots, the two divisions and the second length is needed. That is not an approximation: with d finite and
// its square neither zero nor denormal, u is finite and has d's signs, so u * 0 + c gives c in every bit, but for c = -0, where
// it may give +0; e can then differ from d in the sign of a zero, and only where p is -0 too: -p + (a zero) is +0 with either
// sign. The question is asked with two loads of integers, whose answer no float operation waits for.
//
// Any other cloth: the formula as it stands (Far), with "inside" first, which ends it before the square roots.
// The game's constants here (1, 1/2, infinity, the masks for w) come from its data segment; nothing but the program's start writes
// them (all stores of the recompiled code searched), so they are written out.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 145 cycles against 35 (24 %).
#pragma once

namespace tt::native {

namespace net_823DC530 {

constexpr float kInfinity = std::bit_cast<float>(0x7F800000u);

#if defined(__aarch64__)
// x + y + z of a product of vectors, in the game's order.
TT_INLINE float sum3(f4 v) {
  const float32x4_t n = simde__m128_to_neon_f32(v);
  return vpadds_f32(vget_low_f32(n)) + vgetq_lane_f32(n, 2);
}
// The smaller one; b where a is a NaN that arithmetic gave.
TT_INLINE f4 cap(f4 a, f4 b) { return simde__m128_from_neon_f32(vminnmq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
// A context's vector, whose words stand in reverse.
TT_INLINE f4 reg(const PPCVRegister& r) {
  const float32x4_t v = vrev64q_f32(vld1q_f32(r.f32));
  return simde__m128_from_neon_f32(vextq_f32(v, v, 2));
}
TT_INLINE f4 keep_w(f4 v, f4 from) { return simde__m128_from_neon_f32(vcopyq_laneq_f32(simde__m128_to_neon_f32(v), 3, simde__m128_to_neon_f32(from), 3)); }
#else
TT_INLINE float sum3(f4 v) { return get<0>(v) + get<1>(v) + get<2>(v); }
TT_INLINE f4 cap(f4 a, f4 b) { return simde_mm_min_ps(a, b); }
TT_INLINE f4 reg(const PPCVRegister& r) { return simde_mm_shuffle_ps(simde_mm_loadu_ps(r.f32), simde_mm_loadu_ps(r.f32), 0x1B); }
TT_INLINE f4 keep_w(f4 v, f4 from) { return simde_mm_blend_ps(v, from, 8); }
#endif

// The particle, and only then its page's card: whoever clears a card and reads must not find the old place. (16 bytes on 16: one page.)
TT_INLINE bool Store(uint8_t* base, uint32_t ea, f4 raw) {
  straw(at(base, ea), raw);
  if (*(volatile const uint8_t*)(base + (ea >> 12))) [[unlikely]] card(base, ea, 16);
  return true;
}

// Any R, A and B. ea, raw: the particle and what lies there; L2 = |p - c|^2 as the caller found it.
[[gnu::noinline, gnu::cold]] inline bool Far(uint8_t* base, uint32_t ea, f4 raw, f4 c, uint32_t at_r, uint32_t at_a, uint32_t at_b, float L2) {
  const f4 p = swap(raw), R = ld(at(base, at_r)), one = splat(1.0f), length2 = splat(L2);
  const f4 inside = gt(zero(), sub(length2, mul(R, R)));
  if ((bits(inside) & 7u) == 7u) return Store(base, ea, raw);  // (it stays; the original writes it back too, and marks the card)
  f4 r = rsqrt(length2);
  r = bandn(r, eq(r, splat(kInfinity)));
  r = madd(nmsub(length2, mul(r, r), one), mul(splat(0.5f), r), r);
  const f4 e = sub(p, madd(mul(sub(p, c), r), R, c));
  const f4 k = cap(madd(rsqrt(splat(sum3(mul(e, e)))), ld(at(base, at_a)), ld(at(base, at_b))), one);
  return Store(base, ea, keep_w(swap(sel(inside, p, nmsub(e, k, p))), raw));
}

}  // namespace net_823DC530

inline bool n_823DC530(PPCContext& ctx, uint8_t* base) {
  using namespace net_823DC530;
  const uint8_t* const cloth = at(base, ctx.r3.u32);
  const uint32_t i = ctx.r4.u32, line = i << 4;
  const uint32_t slot = ld32(at(base, ld32(cloth + 12) + (i << 2)));
  const uint32_t ea = (ctx.r5.u32 + (slot << 4)) & ~15u;
  const uint32_t at_b = (ld32(cloth + 48) + line) & ~15u, at_r = (ld32(cloth + 52) + line) & ~15u, at_a = (ld32(cloth + 56) + line) & ~15u;

  ctx.fpscr.enableFlushMode();
  const f4 raw = ldraw(at(base, ea)), p = swap(raw), c = reg(ctx.v1);
  const f4 d = sub(p, c);
  const float L2 = sum3(mul(d, d));
  uint64_t r[2], a[2];
  std::memcpy(r, at(base, at_r), 16), std::memcpy(a, at(base, at_a), 16);
  const bool above_zero_and_finite = std::bit_cast<uint32_t>(L2) - 1u < 0x7F7FFFFFu;  // (no sum of squares is negative)
  if ((r[0] | r[1] | a[0] | a[1]) != 0 || !above_zero_and_finite) [[unlikely]] return Far(base, ea, raw, c, at_r, at_a, at_b, L2);
  const f4 k = cap(add(ld(at(base, at_b)), zero()), splat(1.0f));
  return Store(base, ea, keep_w(swap(nmsub(d, k, p)), raw));
}

}  // namespace tt::native

// sub_82341EF0 - the cloth's distance constraints, one relaxation sweep.
//
//   r3 = count, r4 = particles (16 bytes: position xyz, w), r5 = records (16 bytes: two particle indices as halfwords, then
//   rest length squared, mass share of A, stiffness when compressed), f1 = the step's stiffness.
//
// For a constraint between A and B, with D = A - B, L2 = |D|2 and R2 the rest length squared:
//     t  = 1 - 2 R2 / (R2 + L2)                       (Jakobsen's square-root-free approximation of 1 - R / |D|)
//     k  = L2 < R2 ? give : 1                         (cloth folds easily and does not stretch)
//     A += D * t * (c - share * f1 * k),   B += D * t * ((1 - share) * f1 * k)      (c: 0x82616B30, 0 in the image)
//
// The game does eight constraints a pass, all sixteen positions read before any is written, then written in order (a
// particle named twice in a pass keeps the last write): the sweep's result depends on it, so the passes stay. Inside a pass
// the constraints are independent. The scalars of four (L2, t, k and the two factors) are computed as one vector each;
// the positions stay as they lie in memory and take their factor by lane, so only the squares and the records are
// transposed. The count is rounded up to eight, as there.
//
// The constants in memory are (1, 1, 1, 0) and (0, 0, 0, 0): their first word is taken, for four constraints.
// A particle's w stays: here D.w is cleared. In the game the step's fourth word is whatever the stack holds at r1 - 340: 0 in
// every call seen, so its products there are zeros too. (Until 2026-12-27 a word other than 0 sent the call to the machine copy. It
// is 0 only as long as the game's own code writes the frames around this one: with the callers native, nearly every call went to
// the copy. Checked with 59 other words: equal; an infinity or a NaN there would change the word in the copy, not here.)
// w is no number of the solver's: the marker 0xFFC00001 in most cloths, leftovers like -0.0446814 in one. If it were -0, the game
// would make it +0 for some constraints and this native for others. It never was in 170,000 recorded ones, and watching for it
// takes 179 cycles a pass instead of 161, so it stays (2026-12-28): that is the one changed call in some 50,000 that differs.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// a cloth's sweep 164,102 cycles against 66,542 (41 %), a small one 5,336 against 2,125 (40 %), with every line in the cache.
#pragma once
#include <algorithm>

namespace tt::native {

namespace cloth_82341EF0 {

struct Constants {
  f4 one, c, step, xyz;
};
struct Moved {
  f4 a[4], b[4];
};
// The lowest and highest particle index seen, eight halfwords wide: the pages whose cards are marked at the end.
struct Range {
  i4 low = simde_mm_set1_epi16(-1), high = simde_mm_setzero_si128();
  TT_INLINE void Take(f4 indices) {
    low = simde_mm_min_epu16(low, simde_mm_castps_si128(indices));
    high = simde_mm_max_epu16(high, simde_mm_castps_si128(indices));
  }
  void Mark(uint8_t* base, uint32_t particles) const {
    uint16_t l[8], h[8];
    simde_mm_storeu_si128(l, low), simde_mm_storeu_si128(h, high);
    const uint32_t first = *std::min_element(l, l + 8), last = *std::max_element(h, h + 8);
    card(base, particles + first * 16u, (last - first + 1u) * 16u);
  }
};

// Four constraints: the new positions of their particles.
TT_INLINE void Solve(const uint8_t* rec, const uint8_t* pool, const uint32_t* ia, const uint32_t* ib, const Constants& k, Moved& m, Range& range) {
  const f4 a0 = ld(pool + ia[0]), a1 = ld(pool + ia[1]), a2 = ld(pool + ia[2]), a3 = ld(pool + ia[3]);
  const f4 b0 = ld(pool + ib[0]), b1 = ld(pool + ib[1]), b2 = ld(pool + ib[2]), b3 = ld(pool + ib[3]);
  const f4 d0 = band(sub(a0, b0), k.xyz), d1 = band(sub(a1, b1), k.xyz), d2 = band(sub(a2, b2), k.xyz), d3 = band(sub(a3, b3), k.xyz);
  f4 xx = mul(d0, d0), yy = mul(d1, d1), zz = mul(d2, d2), ww = mul(d3, d3);
  transpose(xx, yy, zz, ww);
  const f4 length2 = add(add(xx, yy), zz);
  f4 indices = ld(rec), rest = ld(rec + 16), share = ld(rec + 32), give = ld(rec + 48);
  transpose(indices, rest, share, give);
  range.Take(indices);
  const f4 t = sub(k.one, mul(rcp(add(rest, length2)), add(rest, rest)));
  const f4 stiff = sel(gt(rest, length2), give, k.one);
  const f4 fa = mul(t, sub(k.c, mul(mul(share, k.step), stiff)));
  const f4 fb = mul(t, mul(mul(sub(k.one, share), k.step), stiff));
  m.a[0] = maddk<0>(d0, fa, a0), m.b[0] = maddk<0>(d0, fb, b0);
  m.a[1] = maddk<1>(d1, fa, a1), m.b[1] = maddk<1>(d1, fb, b1);
  m.a[2] = maddk<2>(d2, fa, a2), m.b[2] = maddk<2>(d2, fb, b2);
  m.a[3] = maddk<3>(d3, fa, a3), m.b[3] = maddk<3>(d3, fb, b3);
}

}  // namespace cloth_82341EF0

inline bool n_82341EF0(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_82341EF0;
  const int32_t count = ctx.r3.s32;
  if (count <= 0) return true;
  ctx.fpscr.enableFlushMode();
  const uint32_t particles = ctx.r4.u32;
  uint8_t* const pool = at(base, particles);
  const uint8_t* rec = at(base, ctx.r5.u32);
  const Constants k{splat(ldf(at(base, 0x825DB920u))), splat(ldf(at(base, 0x82616B30u))), splat(float(ctx.f1.f64)),
                    simde_mm_castsi128_ps(simde_mm_setr_epi32(-1, -1, -1, 0))};
  Range range;

  for (uint32_t pass = (uint32_t(count) + 7u) >> 3; pass != 0; --pass, rec += 128) {
    prefetch(rec + 256), prefetch(rec + 320);  // a pass's records are two lines, and a list is 50 to 65 KB. With the first one alone, a
                                               // sixth of the function's time on the console went to the second (2026-12-29)
    uint32_t a[8], b[8];
    for (int i = 0; i < 8; ++i) {
      const uint32_t both = ld32(rec + 16 * i);
      a[i] = (both >> 16) << 4;
      b[i] = (both & 0xFFFFu) << 4;
    }
    Moved m0, m1;
    Solve(rec, pool, a, b, k, m0, range);
    Solve(rec + 64, pool, a + 4, b + 4, k, m1, range);
    for (int i = 0; i < 4; ++i) st(pool + a[i], m0.a[i]), st(pool + b[i], m0.b[i]);
    for (int i = 0; i < 4; ++i) st(pool + a[4 + i], m1.a[i]), st(pool + b[4 + i], m1.b[i]);
  }
  range.Mark(base, particles);
  return true;
}

}  // namespace tt::native

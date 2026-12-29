// sub_82342BF0 - one step of a player's cloth (a shirt or shorts): 1104 or 1236 free particles, 3344 or 3776 constraints, 9 or 10
// bones, twice a frame on the job threads.
//
//   r3 = the cloth (cloth_steps.h has its layout), f1 = the step's length, r5 = a signal to give once the particles have moved, or 0.
//
//   1. the wearer carries the free particles along with a part of its way (sub_82341AA0)
//   2. each bone's motion, for the collisions: M = (bone now * root now)^-1 * (bone before * root before)
//   3. Verlet: P' = P, P = P + ((P - P') * keep + gravity * t * t)
//   4. the signal, then the sweeps over the constraints with the collisions between them, by the functions that do those
//
// Here:
//   - 1 and 3 are one pass over the two arrays of particles instead of two, four particles at a time, and nothing is read from the
//     cloth in between. (The arrays are 18 to 24 KB each: the game's two passes bring them into the first cache twice.)
//   - 2: no matrix is turned or inverted. A row of a product is a sum of the right matrix's rows, each times one number of
//     the left one's, so nothing is added across a vector; and the inverse of a rotation is its transpose, so M's rows
//     are sums over the lanes of (bone now * root now)'s rows as they stand.
//   - the game first asks for all the constraints' and particles' lines, 840 of them: more than the first cache holds.
//     Here each loop asks for its own, a little ahead (the sweeps' natives do too).
//
// Declined: arrays of particles that overlap (never seen).
//
// Cortex-A57 (llvm-mca): 1 and 3 take 8.2 cycles a particle (the game's code 41), 2 takes 116 a bone (290); with the lines asked
// for, a step's own work is 10,200 cycles for 1104 particles and 9 bones, the game's 49,500.
#pragma once
#include <algorithm>

#include "cpu/hot/natives/cloth_steps.h"

REX_EXTERN(sub_82260CA0);
REX_EXTERN(sub_8233A360);
REX_EXTERN(sub_8233A6B8);

namespace tt::native {

namespace cloth_82342BF0 {

struct Matrix {
  f4 r0, r1, r2, r3;
};
TT_INLINE Matrix Load(const uint8_t* m) { return {ld(m), ld(m + 16), ld(m + 32), ld(m + 48)}; }

#if defined(__aarch64__)
// v's bytes as they go to memory, with the first word of old as the fourth.
TT_INLINE f4 put_w(f4 v, f4 old) { return simde__m128_from_neon_f32(vcopyq_laneq_f32(simde__m128_to_neon_f32(v), 3, simde__m128_to_neon_f32(old), 0)); }
#else
TT_INLINE f4 put_w(f4 v, f4 old) { return simde_mm_insert_ps(v, old, 0x30); }
#endif

// x * r0 + y * r1 + z * r2, the numbers in lane K of three vectors. The game's sum starts from a zero, which only shows
// where all three products are -0.
template <int X, int Y, int Z>
TT_INLINE f4 Turn(const Matrix& m, f4 x, f4 y, f4 z) {
  return add(add(mulk<X>(m.r0, x), mulk<Y>(m.r1, y)), add(mulk<Z>(m.r2, z), zero()));
}
TT_INLINE f4 Place(const Matrix& m, f4 v) { return add(add(mulk<0>(m.r0, v), mulk<1>(m.r1, v)), add(mulk<2>(m.r2, v), m.r3)); }
TT_INLINE Matrix Product(const Matrix& a, const Matrix& b) {
  return {Turn<0, 1, 2>(b, a.r0, a.r0, a.r0), Turn<0, 1, 2>(b, a.r1, a.r1, a.r1), Turn<0, 1, 2>(b, a.r2, a.r2, a.r2), Place(b, a.r3)};
}
// 0 - a . b, y first; the fused steps round to double and then to single, as the game's scalar code does.
TT_INLINE float Against(f4 a, f4 b) {
  const float y = get<1>(a) * get<1>(b);
  const float yx = float(std::fma(double(get<0>(b)), double(get<0>(a)), double(y)));
  return 0.0f - float(std::fma(double(get<2>(b)), double(get<2>(a)), double(yx)));
}

// The cloth's bones: +256 -> their numbers, +260 how many. The skeleton: +120 -> the bones' matrices now, +124 -> a step
// ago. A row's fourth word at the target becomes what its first word was (the game's shuffle; nothing reads it).
inline void BoneMotions(uint8_t* base, const uint8_t* cloth, const uint8_t* root) {
  const uint32_t count = ld16(cloth + 260);
  if (count == 0) return;
  const uint8_t* const skeleton = at(base, ld32(at(base, ld32(root + 4) + 12)));
  const uint32_t now = ld32(skeleton + 120), before = ld32(skeleton + 124);
  const uint8_t* const numbers = at(base, ld32(cloth + 256));
  const uint32_t target = ld32(cloth + 320) & ~15u;
  uint8_t* out = at(base, target);
  const Matrix root_now = Load(root + 16), root_before = Load(cloth + 176);
  for (uint32_t i = 0; i < count; ++i, out += 64) {
    const uint32_t bone = ld32(numbers + 4 * i) << 6;
    const Matrix a = Product(Load(at(base, (now + bone) & ~15u)), root_now);
    const Matrix b = Product(Load(at(base, (before + bone) & ~15u)), root_before);
    const f4 back = make(Against(a.r0, a.r3), Against(a.r1, a.r3), Against(a.r2, a.r3), 0.0f);
    const f4 m0 = Turn<0, 0, 0>(b, a.r0, a.r1, a.r2), m1 = Turn<1, 1, 1>(b, a.r0, a.r1, a.r2), m2 = Turn<2, 2, 2>(b, a.r0, a.r1, a.r2);
    const f4 m3 = Place(b, back);
    straw(out, put_w(swap(m0), ldraw(out))), straw(out + 16, put_w(swap(m1), ldraw(out + 16)));
    straw(out + 32, put_w(swap(m2), ldraw(out + 32))), straw(out + 48, put_w(swap(m3), ldraw(out + 48)));
  }
  card(base, target, count * 64);
}

// The collisions with the wearer's body: sub_8233A360 has nothing to do for a cloth without edges to test (+276).
TT_INLINE void Collide(PPCContext& ctx, uint8_t* base, uint32_t cloth, uint32_t between) {
  const uint8_t* const c = at(base, cloth);
  if (ld32(c) == 0) return;
  if (ld16(c + 276) != 0) {
    ctx.r3.u64 = cloth;
    sub_8233A360(ctx, base);
  }
  ctx.r3.u64 = cloth, ctx.r4.u64 = between;
  sub_8233A6B8(ctx, base);
}

}  // namespace cloth_82342BF0

inline bool n_82342BF0(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_steps;
  using namespace cloth_82342BF0;
  const uint32_t cloth = ctx.r3.u32, signal = ctx.r5.u32, caller = ctx.r1.u32, frame = caller - 448u;
  uint8_t* const c = at(base, cloth);
  const Particles p = Find(base, c);
  const uint32_t root = ld32(c), now = ld32(c + 28);
  const int32_t from = int32_t(ld32(c + 8)), end = int32_t(ld32(c + 52)), carried_end = root != 0 ? int32_t(ld16(c + 32)) : from;
  if (!Apart(p, std::max(end, carried_end) - from)) [[unlikely]] return false;

  const float keep = ldf(c + 64);
  Step s = Begin(base, cloth, ctx.f1.f64, ldf(at(base, frame + 92)));
  ctx.fpscr.enableFlushMode();
  if (root != 0) {
    const uint8_t* const r = at(base, root);
    s.carried = Carried(base, cloth, r);
    BoneMotions(base, c, r);
  }
  const int32_t both = std::min(end, carried_end), rest = std::max(from, both);
  Run<true, true>(p, from, both, s);
  if (end != carried_end) [[unlikely]] Run<true, false>(p, rest, carried_end, s), Run<false, true>(p, rest, end, s);
  if (const int32_t last = std::max(end, carried_end); from < last) Mark(base, p, from, last);

  ctx.r1.u64 = frame;
  if (signal != 0) {
    ctx.r3.u64 = signal, ctx.r4.u64 = 0;
    sub_82260CA0(ctx, base);
  }
  const uint32_t records = ld32(c + 160);
  DampedSweep(ctx, base, ld32(c + 48), now, ld32(c + 36), records, kOnes, ldf(c + 140));
  int32_t to_collision = int32_t(ld16(c + 58)), since_stretch = 0;
  for (int32_t sweep = 1; sweep < int32_t(ld16(c + 56)); ++sweep) {
    Sweep(ctx, base, ld32(c + 48), now, records, ldf(c + 144));
    if (++since_stretch == int32_t(ld16(c + 60)) && c[156] == 1) {
      DampedSweep(ctx, base, ld16(c + 172), now, ld32(c + 36), ld32(c + 168), kZeros, ldf(c + 140));
      since_stretch = 0;
    }
    if (--to_collision == 0) {
      Collide(ctx, base, cloth, 1);
      to_collision = int32_t(ld16(c + 58));
    }
  }
  Collide(ctx, base, cloth, 0);
  ctx.r1.u64 = caller;

  End(base, cloth, keep);
  if (const uint32_t wearer = ld32(c); wearer != 0) {
    const uint8_t* const matrix = at(base, wearer + 16);
    straw(c + 240, ldraw(c + 224));
    const f4 r0 = ldraw(matrix), r1 = ldraw(matrix + 16), r2 = ldraw(matrix + 32), r3 = ldraw(matrix + 48);
    straw(c + 176, r0), straw(c + 192, r1), straw(c + 208, r2), straw(c + 224, r3);
    card(base, cloth + 176, 80);
  }
  return true;
}

}  // namespace tt::native

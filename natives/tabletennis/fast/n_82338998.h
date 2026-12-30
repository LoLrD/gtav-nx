// sub_82338998 - the net against one body (the ball), before the net's step: which particles does the body pass over in this step?
//
//   r3 = the net (cloth_steps.h has its layout), r4 = the body's shape: +0 -> its functions, +8 its radius, +48 its center,
//   r5, r6 = the body's matrix a step ago and now (four rows, the last one its place), r7 = the share of its speed a particle
//   keeps (a vector), r8 = the shortest way that counts, squared (a vector; all four words count).
//
// Seen from the body, a particle P (P' a step ago) goes from a to b, with rows R, place T of the two matrices:
//     a = R1 (P - T1),   b = R2 (P + (P - P') * keep - T2),   d = b - a
//     near:  |(a + b) / 2 - center|2 < radius2   and   |d|2 > shortest
// For the near ones, in the particles' order, the shape's own test (function +76) is asked where the way a -> b enters it, and
// sub_823387B8 puts the particle there.
//
// The game goes by eights, and a mistake of its own is kept: the first particle of an eight is given the second one's b.
//
// The game works out a and b for each of the 446 particles, 100 cycles each, and writes them to its stack. In 36 of 42
// recorded calls the ball is more than 30 cm away from the whole net, and one call has near particles (two). So here:
//   - 32 particles a time are first one box: their least and greatest coordinates and their longest way in a step, four
//     operations a particle. (a + b) / 2 - center is linear in P and P - P', so along each axis of the body it cannot be
//     nearer to 0 than the box's middle is, less what the box's half size and the way can add. If that is more than the radius
//     along any axis, no particle of the 32 is near. Rounding (the game's and this) is covered by a margin of 1e-5 of
//     all numbers that take part; a NaN never dismisses a box, and a particle that is one is never near.
//   - a box that is not dismissed is worked out exactly, one vector a coordinate for four particles, no sum across a vector.
//   - only a near particle's a and b are written to the stack, for the two functions that are called.
//
// Declined: nothing.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the net's 446 particles 28,706 cycles, always, against 3,196 while the ball is away (11 %) and 11,655 at the net (41 %); 18 with
// no particle.
#pragma once
#include <limits>

#include "cpu/hot/natives/cloth_steps.h"

REX_EXTERN(sub_823387B8);

namespace tt::native {

namespace net_82338998 {

#if defined(__aarch64__)
// The smaller, the greater, and |a - b|; a NaN in v leaves the bound alone.
TT_INLINE f4 lower(f4 v, f4 bound) { return simde__m128_from_neon_f32(vminnmq_f32(simde__m128_to_neon_f32(v), simde__m128_to_neon_f32(bound))); }
TT_INLINE f4 higher(f4 v, f4 bound) { return simde__m128_from_neon_f32(vmaxnmq_f32(simde__m128_to_neon_f32(v), simde__m128_to_neon_f32(bound))); }
TT_INLINE f4 distance(f4 a, f4 b) { return simde__m128_from_neon_f32(vabdq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
TT_INLINE f4 absolute(f4 a) { return simde__m128_from_neon_f32(vabsq_f32(simde__m128_to_neon_f32(a))); }
// One load each: GCC would pair them (LDP of two vectors is four operations on this core, two loads are two).
TT_INLINE f4 single(const uint8_t* p) {
  uint8x16_t v;
  asm("ldr %q0, %1" : "=w"(v) : "m"(*reinterpret_cast<const uint8x16_t*>(p)));
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vrev32q_u8(v)));
}
#else
TT_INLINE f4 single(const uint8_t* p) { return ld(p); }
TT_INLINE f4 lower(f4 v, f4 bound) { return simde_mm_min_ps(v, bound); }
TT_INLINE f4 higher(f4 v, f4 bound) { return simde_mm_max_ps(v, bound); }
TT_INLINE f4 absolute(f4 a) { return band(a, simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7FFFFFFF))); }
TT_INLINE f4 distance(f4 a, f4 b) { return absolute(sub(a, b)); }
#endif

struct Matrix {
  f4 r0, r1, r2, place;
};
TT_INLINE Matrix Load(const uint8_t* m) { return {ld(m), ld(m + 16), ld(m + 32), ld(m + 48)}; }

// A matrix by columns: M v = x * v.x + y * v.y + z * v.z, a lane an axis of the body.
struct Columns {
  f4 x, y, z;
  explicit Columns(const Matrix& m) {
    f4 a = m.r0, b = m.r1, c = m.r2, d = zero();
    transpose(a, b, c, d);
    x = a, y = b, z = c;
  }
  TT_INLINE f4 Of(f4 v) const { return maddk<2>(z, v, maddk<1>(y, v, mulk<0>(x, v))); }
};

constexpr int32_t kBox = 32;

// Which boxes can hold a near particle.
struct Boxes {
  Columns middle, size, way;  // of the matrix (R1 + R2) / 2; of |R1| + |R2|, halved; of |R2| * |keep|, halved
  f4 origin, limit;

  TT_INLINE Boxes(const Matrix& was, const Matrix& is, f4 center, f4 keep, float radius) : middle(was), size(was), way(is) {
    const Columns r1(was), r2(is);
    const f4 half = splat(0.5f), more = splat(0.501f), pull = mul(absolute(keep), more);
    const f4 a[3] = {r1.x, r1.y, r1.z}, b[3] = {r2.x, r2.y, r2.z};
    f4* const m[3] = {&middle.x, &middle.y, &middle.z};
    f4* const s[3] = {&size.x, &size.y, &size.z};
    for (int k = 0; k < 3; ++k) *m[k] = mul(add(a[k], b[k]), half), *s[k] = mul(add(absolute(a[k]), absolute(b[k])), more);
    way.x = mulk<0>(absolute(r2.x), pull), way.y = mulk<1>(absolute(r2.y), pull), way.z = mulk<2>(absolute(r2.z), pull);
    origin = add(mul(add(r1.Of(was.place), r2.Of(is.place)), half), center);
    const f4 numbers = add(add(size.Of(absolute(was.place)), size.Of(absolute(is.place))), absolute(center));
    const float r = std::fabs(radius) * 1.001f;
    limit = add(make(r, r, r, std::numeric_limits<float>::infinity()), mul(numbers, splat(2e-5f)));
  }
  // n > 0 particles.
  TT_INLINE bool Far(const uint8_t* now, const uint8_t* before, int32_t n) const {
    const f4 most = splat(std::numeric_limits<float>::infinity());
    f4 low0 = most, low1 = most, high0 = bxor(most, splat(-0.0f)), high1 = high0, way0 = zero(), way1 = way0;
    const int64_t to_before = before - now;
    for (const uint8_t* const last = now + (n & ~1) * 16; now != last; now += 32) {
      const f4 p = single(now), q = single(now + 16);
      const f4 dp = distance(p, single(now + to_before)), dq = distance(q, single(now + to_before + 16));
      low0 = lower(p, low0), high0 = higher(p, high0), way0 = higher(dp, way0);
      low1 = lower(q, low1), high1 = higher(q, high1), way1 = higher(dq, way1);
    }
    if (n & 1) {
      const f4 p = ld(now);
      low0 = lower(p, low0), high0 = higher(p, high0), way0 = higher(distance(p, ld(now + to_before)), way0);
    }
    const f4 low = lower(low0, low1), high = higher(high0, high1);
    const f4 twice = add(low, high), half = splat(0.5f);
    const f4 extent = madd(absolute(twice), splat(1e-5f), mul(sub(high, low), half));
    const f4 at_middle = absolute(sub(middle.Of(mul(twice, half)), origin));
    return any(gt(at_middle, add(add(size.Of(extent), way.Of(higher(way0, way1))), limit)));
  }
};

// Four vectors a side: x, y, z of four particles.
struct Four {
  f4 x, y, z;
};
TT_INLINE Four Gather(const uint8_t* p) {
  f4 a = ld(p), b = ld(p + 16), c = ld(p + 32), d = ld(p + 48);
  transpose(a, b, c, d);
  return {a, b, c};
}
TT_INLINE f4 Square(const Four& v) { return add(add(mul(v.x, v.x), mul(v.y, v.y)), mul(v.z, v.z)); }
// The game's sums start from a zero: a sum of three -0 is +0.
TT_INLINE f4 Row(f4 row, const Four& v) { return add(add(mulk<0>(v.x, row), mulk<1>(v.y, row)), add(mulk<2>(v.z, row), zero())); }
TT_INLINE Four Seen(const Matrix& m, const Four& p) {
  const Four v{sub(p.x, lane<0>(m.place)), sub(p.y, lane<1>(m.place)), sub(p.z, lane<2>(m.place))};
  return {Row(m.r0, v), Row(m.r1, v), Row(m.r2, v)};
}
// (x, y, z, y): what the game's shuffles make of a point.
TT_INLINE void Put(uint8_t* to, const Four& v, int k) {
  float x[4], y[4], z[4];
  simde_mm_storeu_ps(x, v.x), simde_mm_storeu_ps(y, v.y), simde_mm_storeu_ps(z, v.z);
  stf(to, x[k]), stf(to + 4, y[k]), stf(to + 8, z[k]), stf(to + 12, y[k]);
}

// The near particles found: their numbers and ways on the guest's stack, where the game has them too.
struct Near {
  uint8_t *numbers, *ways;
  uint32_t count = 0;
};

struct Exact {
  Matrix was, is;
  f4 center, keep, radius2, shortest;

  [[gnu::noinline]] void Test(const uint8_t* now, const uint8_t* before, int32_t first, int32_t from, int32_t end, Near& close) const {
    for (int32_t i = first; i < end; i += 4) {
      const Four p = Gather(now + int64_t(i) * 16), q = Gather(before + int64_t(i) * 16);
      const Four next{maddk<0>(sub(p.x, q.x), keep, p.x), maddk<1>(sub(p.y, q.y), keep, p.y), maddk<2>(sub(p.z, q.z), keep, p.z)};
      const Four a = Seen(was, p), b = Seen(is, next);
      const Four d{sub(b.x, a.x), sub(b.y, a.y), sub(b.z, a.z)};
      const f4 half = splat(0.5f);
      const Four e{sub(madd(d.x, half, a.x), lane<0>(center)), sub(madd(d.y, half, a.y), lane<1>(center)), sub(madd(d.z, half, a.z), lane<2>(center))};
      // The game compares radius2 + |d|2 * (0.5, 0.5, 0.5, 0) and wants all four lanes: the last one decides.
      const f4 way2 = Square(d);
      const f4 is_near = band(gt(madd(way2, zero(), radius2), Square(e)), gt(way2, shortest));
      if (!any(is_near)) [[likely]] continue;
      for (uint32_t m = bits(is_near); m != 0; m &= m - 1) {
        const int k = __builtin_ctz(m);
        if (i + k < from || i + k >= end) continue;
        st32(close.numbers + 4 * close.count, uint32_t(i + k));
        Put(close.ways + 32 * close.count, a, k), Put(close.ways + 32 * close.count + 16, b, ((i + k) & 7) == 0 ? 1 : k);
        ++close.count;
      }
    }
  }
};

// The near particles one after the other: the shape's test of the way (2: the call's own constant, 0x8202D138), and the answer's
// place and depth to sub_823387B8. The answer: +0 a count, +16 and +32 two vectors, +48, +52 numbers (0), +56 0, +60 -1, +64 -1 and 0
// (halfwords), +68 a byte, +70 a halfword.
[[gnu::noinline, gnu::cold]] inline void Meet(PPCContext& ctx, uint8_t* base, uint32_t net, uint32_t shape, uint32_t is, uint32_t frame,
                                              uint32_t numbers, uint32_t ways, uint32_t count) {
  const uint8_t* const c = at(base, net);
  const uint32_t particles = ld32(c + 28), answer = frame + 368u;
  uint8_t* const a = at(base, answer);
  for (uint32_t i = 0; i < count; ++i) {
    const int32_t particle = int32_t(ld32(at(base, numbers + 4 * i)));
    st32(a, 0);
    straw(a + 16, zero()), straw(a + 32, zero());
    st32(a + 48, 0), st32(a + 52, 0), st32(a + 56, 0), st32(a + 60, 0xFFFFFFFFu), st32(a + 64, 0xFFFF0000u);
    a[68] = 0, st16(a + 70, 0);
    if (particle >= int32_t(ld32(c + 52))) continue;
    ctx.r3.u64 = shape, ctx.r4.u64 = ways + 32 * i, ctx.r5.u64 = answer, ctx.f1.f64 = 2.0;
    REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, shape)) + 76)));
    if ((ctx.r3.u32 & 0xFFu) == 0) continue;
    st(at(base, frame + 256), splat(ldf(a + 48)));
    ctx.r3.u64 = net, ctx.r4.u64 = is, ctx.r5.u64 = answer + 16, ctx.r6.u64 = frame + 256, ctx.r7.u64 = ways + 32 * i;
    ctx.r8.u64 = particles, ctx.r9.u64 = uint32_t(particle);
    sub_823387B8(ctx, base);
  }
}

}  // namespace net_82338998

inline bool n_82338998(PPCContext& ctx, uint8_t* base) {
  using namespace net_82338998;
  const uint32_t net = ctx.r3.u32, shape = ctx.r4.u32, is_ea = ctx.r6.u32;
  const uint8_t* const c = at(base, net);
  const uint8_t* const body = at(base, shape);
  const int32_t from = int32_t(ld32(c + 8)), end = int32_t(ld32(c + 52));
  // Three arguments go to their places in the caller's frame, as the game's code has it.
  uint8_t* const arguments = at(base, ctx.r1.u32 + 20u);
  st32(arguments, net), st32(arguments + 8, shape), st32(arguments + 32, ctx.r7.u32);
  // The game goes by eights: what lies before the first whole eight is left out.
  const int32_t first = int32_t((uint32_t(from) + 7u) & ~7u);
  if (first >= end) return true;
  ctx.fpscr.enableFlushMode();
  const uint8_t* const now = at(base, ld32(c + 28));
  const uint8_t* const before = at(base, ld32(c + 36));

  const uint8_t* const least = at(base, ctx.r8.u32);
  float shortest = ldf(least);
  for (int k = 1; k < 4; ++k) {
    const float w = ldf(least + 4 * k);
    if (!(w <= shortest)) shortest = w;  // the greatest of the four
    if (__builtin_isnan(w) || __builtin_isnan(ldf(least))) return true;  // no way is longer than a NaN
  }
  const float radius = ldf(body + 8);
  const Matrix was = Load(at(base, ctx.r5.u32)), is = Load(at(base, is_ea));
  const Exact exact{was, is, ld(body + 48), ld(at(base, ctx.r7.u32)), splat(radius * radius), splat(shortest)};
  const Boxes boxes(was, is, exact.center, exact.keep, radius);

  // The game's two arrays on its stack: 4 and 32 bytes for each particle.
  const uint32_t caller = ctx.r1.u32, frame = caller - 624u, eights = (uint32_t(end) + 7u) & ~7u;
  const uint32_t upper = frame - ((eights * 4u + 15u) & ~15u), lower_end = upper - ((eights * 32u + 15u) & ~15u);
  Near close{at(base, upper + 80), at(base, lower_end + 80)};
  for (int32_t i = first; i < end; i += kBox) {
    const int32_t n = end - i < kBox ? end - i : kBox;
    prefetch(now + int64_t(i) * 16 + 512), prefetch(before + int64_t(i) * 16 + 512);
    if (!boxes.Far(now + int64_t(i) * 16, before + int64_t(i) * 16, n)) [[unlikely]] exact.Test(now, before, i, from, i + n, close);
  }
  if (close.count != 0) [[unlikely]] {
    ctx.r1.u64 = lower_end;
    Meet(ctx, base, net, shape, is_ea, frame, upper + 80, lower_end + 80, close.count);
    ctx.r1.u64 = caller;
  }
  return true;
}

}  // namespace tt::native

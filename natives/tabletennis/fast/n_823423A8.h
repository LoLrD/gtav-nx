// sub_823423A8 - the cloth's distance constraints with true lengths, one relaxation sweep that also damps.
//
//   r3 = count, r4 = particles now, r5 = particles a step ago (both 16 bytes: xyz, w), r6 = records (16 bytes: two particle
//   indices as halfwords, then rest length squared R2, mass share of A, stiffness when compressed), r9 = the address of the
//   stiffness when stretched (a vector: (1, 1, 1, 0) or zeros), f1 = the damping.
//
// For a constraint between A and B (now) and A', B' (a step ago), with D = A - B and L = |D|:
//     U  = D / L                                         (1/L is the estimate of 1/sqrt(|D|2), L the estimate of its inverse)
//     R  = R2 * r, r = 1/sqrt(R2) with one Newton step   (r = 0 where R2 is 0)
//     k  = |D|2 < R2 ? stiffness compressed : stiffness stretched
//     g  = U . ((A' - A) - (B' - B)) * f1                (how fast the two part, along the constraint)
//     A  += U * (L - R) * -share * k,       B  += U * (L - R) * (1 - share) * k
//     A' += U * g * -share,                 B' += U * g * (1 - share)
//
// The game does eight constraints a pass: every position of the pass is read before any is written, then all of "now" and
// then all of "a step ago" are written in order (a particle named twice in a pass keeps the last write; some cloths have one in
// nearly every pass). The result of the sweep depends on it, so the passes stay. Inside a pass the constraints are
// independent. The count is rounded up to eight, as there.
//
// Layout: four constraints at a time. The positions stay as they lie in memory; every scalar above is one vector for four
// constraints, and the four factors go back to the positions by lane. Transposed are only D (for the squares), the products
// of the dot product and the records (by their load). The first four constraints' results wait on the stack until the other
// four have read theirs. A constraint is one chain of 130 cycles (1/L, then L), so what does not depend on it stands beside
// it: the rest lengths and the velocities, the first four's stores beside the last four's 1/L, and the next records' estimates.
//
// The fourth lane. The constants in memory are (1, 1, 1, 0) and (0.5, 0.5, 0.5, 0): for w the game's formula has 0 where xyz
// have 1 and 0.5, so w gets factors of its own. In nearly every pass all eight D.w are NaN (a tag spreads to every
// particle in a cloth's first sweep), and then the four new w's are that NaN whatever the factor. A pass with a number in any
// D.w leaves the fast loop for PassW, which computes both sets of factors.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// a cloth's sweep 304,831 cycles against 118,840 (39 %), a smaller one 126,471 against 49,254 (39 %), with every line in the cache.
#pragma once
#include <algorithm>
#include <utility>

namespace tt::native {

namespace cloth_823423A8 {

// f.operator()<0>() ... <N - 1>(), written out.
template <int N, class F>
TT_INLINE void Each(F&& f) {
  [&]<int... I>(std::integer_sequence<int, I...>) __attribute__((always_inline)) { (f.template operator()<I>(), ...); }(std::make_integer_sequence<int, N>{});
}

struct Records {
  f4 indices, rest, share, give;
};

#if defined(__aarch64__)
TT_INLINE float32x4_t N(f4 v) { return simde__m128_to_neon_f32(v); }
TT_INLINE f4 V(float32x4_t v) { return simde__m128_from_neon_f32(v); }
TT_INLINE f4 V(uint32x4_t v) { return simde__m128_from_neon_f32(vreinterpretq_f32_u32(v)); }
TT_INLINE uint32x4_t U(f4 v) { return vreinterpretq_u32_f32(N(v)); }
// (a.xy, b.xy) and (a.zw, b.zw). GCC writes ZIP1 / ZIP2 for these, three operations each on this core; TRN is one.
TT_INLINE f4 Low(f4 a, f4 b) {
  float32x4_t r;
  asm("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return V(r);
}
TT_INLINE f4 High(f4 a, f4 b) {
  float32x4_t r;
  asm("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return V(r);
}
TT_INLINE f4 Even(f4 a, f4 b) { return V(vtrn1q_f32(N(a), N(b))); }
TT_INLINE f4 Odd(f4 a, f4 b) { return V(vtrn2q_f32(N(a), N(b))); }
// Four records, one vector a field (the indices as they lie in memory).
TT_INLINE Records Load(const uint8_t* p) {
  const uint32x4x4_t r = vld4q_u32(reinterpret_cast<const uint32_t*>(p));
  return {V(r.val[0]), swap(V(r.val[1])), swap(V(r.val[2])), swap(V(r.val[3]))};
}
TT_INLINE uint16x8_t Highest(uint16x8_t high, f4 indices) { return vmaxq_u16(high, vreinterpretq_u16_u8(vrev16q_u8(vreinterpretq_u8_u32(U(indices))))); }
TT_INLINE uint32_t Highest(uint16x8_t high) { return vmaxvq_u16(high); }
using Indices = uint16x8_t;
TT_INLINE Indices None() { return vdupq_n_u16(0); }
// The particle of an index: one operation (GCC makes two and a register offset, which costs each load one more).
TT_INLINE uint8_t* First(uint8_t* pool, uint32_t both) {
  uint8_t* p;
  asm("add %0, %1, %w2, uxtw #4" : "=r"(p) : "r"(pool), "r"(both >> 16));
  return p;
}
TT_INLINE uint8_t* Second(uint8_t* pool, uint32_t both) {
  uint8_t* p;
  asm("add %0, %1, %w2, uxth #4" : "=r"(p) : "r"(pool), "r"(both));
  return p;
}
// ST1: an STR costs one operation more.
TT_INLINE void Store(uint8_t* p, f4 v) { asm("st1 {%1.16b}, %0" : "=Q"(*reinterpret_cast<uint8x16_t*>(p)) : "w"(N(v))); }
// Stores and steps the address to the same particle a step ago.
TT_INLINE void StoreStep(uint8_t*& p, f4 v, int64_t step) {
  asm("st1 {%2.16b}, [%1], %3" : "=m"(*reinterpret_cast<uint8x16_t*>(p)), "+r"(p) : "w"(N(v)), "r"(step));
}
TT_INLINE f4 IntGreater(f4 a, f4 b) { return V(vcgtq_s32(vreinterpretq_s32_f32(N(a)), vreinterpretq_s32_f32(N(b)))); }
TT_INLINE f4 IntEqual(f4 a, f4 b) { return V(vceqq_u32(U(a), U(b))); }
// Eight results of subtractions: all NaN (quiet, as every result is).
TT_INLINE bool AllNan(f4 a, f4 b) { return vminvq_u32(vshlq_n_u32(vandq_u32(U(a), U(b)), 1)) >= 0xFF800000u; }
// p + v * f.K
template <int K>
TT_INLINE f4 Move(f4 v, f4 f, f4 p) { return maddk<K>(v, f, p); }
TT_INLINE f4 Move(f4 v, f4 f, f4 p) { return madd(v, f, p); }
#else
TT_INLINE f4 Low(f4 a, f4 b) { return simde_mm_movelh_ps(a, b); }
TT_INLINE f4 High(f4 a, f4 b) { return simde_mm_movehl_ps(b, a); }
TT_INLINE f4 Even(f4 a, f4 b) { return simde_mm_shuffle_ps(simde_mm_shuffle_ps(a, b, 0x88), simde_mm_shuffle_ps(a, b, 0x88), 0xD8); }
TT_INLINE f4 Odd(f4 a, f4 b) { return simde_mm_shuffle_ps(simde_mm_shuffle_ps(a, b, 0xDD), simde_mm_shuffle_ps(a, b, 0xDD), 0xD8); }
TT_INLINE Records Load(const uint8_t* p) {
  Records r{ldraw(p), ld(p + 16), ld(p + 32), ld(p + 48)};
  r.indices = swap(r.indices);
  transpose(r.indices, r.rest, r.share, r.give);
  return r;
}
using Indices = i4;
TT_INLINE Indices Highest(Indices high, f4 indices) { return simde_mm_max_epu16(high, simde_mm_castps_si128(indices)); }
TT_INLINE uint32_t Highest(Indices high) {
  uint16_t h[8];
  simde_mm_storeu_si128(reinterpret_cast<i4*>(h), high);
  return *std::max_element(h, h + 8);
}
TT_INLINE Indices None() { return simde_mm_setzero_si128(); }
TT_INLINE uint8_t* First(uint8_t* pool, uint32_t both) { return pool + (uint64_t(both >> 16) << 4); }
TT_INLINE uint8_t* Second(uint8_t* pool, uint32_t both) { return pool + (uint64_t(uint16_t(both)) << 4); }
TT_INLINE void Store(uint8_t* p, f4 v) { straw(p, v); }
TT_INLINE void StoreStep(uint8_t*& p, f4 v, int64_t step) { straw(p, v), p += step; }
TT_INLINE f4 IntGreater(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_cmpgt_epi32(simde_mm_castps_si128(a), simde_mm_castps_si128(b))); }
TT_INLINE f4 IntEqual(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_cmpeq_epi32(simde_mm_castps_si128(a), simde_mm_castps_si128(b))); }
TT_INLINE bool AllNan(f4 a, f4 b) { return !any(bor(eq(a, a), eq(b, b))); }
// v * f + p with the factors in this order: of two NaNs x86 keeps the first, and the compiler would swap them.
TT_INLINE f4 Move(f4 v, f4 f, f4 p) {
  asm("mulps %1, %0\n\taddps %2, %0" : "+x"(v) : "x"(f), "x"(p));
  return v;
}
template <int K>
TT_INLINE f4 Move(f4 v, f4 f, f4 p) { return Move(v, lane<K>(f), p); }
#endif

// The sums x x' + y y' + z z' of four vectors of products.
TT_INLINE f4 Sum3(const f4* v) {
  const f4 p = Even(v[0], v[1]), q = Even(v[2], v[3]), r = Odd(v[0], v[1]), s = Odd(v[2], v[3]);
  return add(add(Low(p, q), Low(r, s)), High(p, q));
}

struct Constants {
  f4 one, half, zero, stretched;
};
// R = R2 / sqrt(R2) from R2 and the estimate of 1 / sqrt(R2): one Newton step; 0 where R2 is 0 (an infinite estimate).
TT_INLINE f4 Length(f4 rest2, f4 estimate, const Constants& k) {
  const f4 e = sel(IntEqual(estimate, splat(std::bit_cast<float>(0x7F800000u))), k.zero, estimate);
  return mul(rest2, madd(mul(k.half, e), nmsub(rest2, mul(e, e), k.one), e));
}
// Both lengths squared are positive numbers (or the result is NaN whatever is chosen), so their bits compare as integers.
TT_INLINE f4 Stiffness(f4 rest2, f4 give, f4 length2, const Constants& k) { return sel(IntGreater(rest2, length2), give, k.stretched); }

struct Sweep {
  uint8_t *pool, *old;
  Constants xyz, w;
  f4 damping;
  Indices high;
};

// Eight constraints with numbers among their D.w: the same, with the fourth lane's own factors.
[[gnu::noinline, gnu::cold]] inline void PassW(Sweep& s, const uint8_t* rec) {
  f4 now[16], before[16];
  uint32_t at[16];
  for (int i = 0; i < 8; ++i) {
    const uint32_t both = ld32(rec + 16 * i);
    at[2 * i] = (both >> 16) << 4, at[2 * i + 1] = (both & 0xFFFFu) << 4;
  }
  for (int i = 0; i < 16; ++i) now[i] = ld(s.pool + at[i]), before[i] = ld(s.old + at[i]);
  const f4 fourth = simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0, -1));
  for (int h = 0; h < 2; ++h) {
    f4 *const n = now + 8 * h, *const o = before + 8 * h;
    f4 d[4], v[4];
    for (int i = 0; i < 4; ++i) {
      d[i] = sub(n[2 * i], n[2 * i + 1]);
      v[i] = sub(sub(o[2 * i], n[2 * i]), sub(o[2 * i + 1], n[2 * i + 1]));
    }
    f4 x = d[0], y = d[1], z = d[2], w = d[3], vx = v[0], vy = v[1], vz = v[2], vw = v[3];
    transpose(x, y, z, w), transpose(vx, vy, vz, vw);
    const f4 length2 = add(add(mul(x, x), mul(y, y)), mul(z, z));
    const f4 inverse = rsqrt(length2), length = rcp(inverse);
    x = mul(x, inverse), y = mul(y, inverse), z = mul(z, inverse), w = mul(w, inverse);
    const f4 g = mul(add(add(mul(vx, x), mul(vy, y)), mul(vz, z)), s.damping);
    const Records r = Load(rec + 64 * h);
    s.high = Highest(s.high, r.indices);
    // One row a field: now A, now B, before A, before B; for xyz and for w.
    f4 f[2][4];
    for (int c = 0; c < 2; ++c) {
      const Constants& k = c ? s.w : s.xyz;
      const f4 stretch = sub(length, Length(r.rest, rsqrt(r.rest), k)), stiff = Stiffness(r.rest, r.give, length2, k);
      const f4 a = sub(k.zero, r.share), b = sub(k.one, r.share);
      f[c][0] = mul(stretch, mul(a, stiff)), f[c][1] = mul(stretch, mul(b, stiff)), f[c][2] = mul(g, a), f[c][3] = mul(g, b);
      transpose(f[c][0], f[c][1], f[c][2], f[c][3]);  // now one row a constraint
    }
    transpose(x, y, z, w);
    const f4 u[4] = {x, y, z, w};
    for (int i = 0; i < 4; ++i) {
      const f4 a = f[0][i], b = f[1][i];
      n[2 * i] = Move(u[i], sel(fourth, lane<0>(b), lane<0>(a)), n[2 * i]);
      n[2 * i + 1] = Move(u[i], sel(fourth, lane<1>(b), lane<1>(a)), n[2 * i + 1]);
      o[2 * i] = Move(u[i], sel(fourth, lane<2>(b), lane<2>(a)), o[2 * i]);
      o[2 * i + 1] = Move(u[i], sel(fourth, lane<3>(b), lane<3>(a)), o[2 * i + 1]);
    }
  }
  for (int i = 0; i < 16; ++i) st(s.pool + at[i], now[i]);
  for (int i = 0; i < 16; ++i) st(s.old + at[i], before[i]);
}

// Four records; the estimate of 1 / sqrt(R2) runs ahead of their constraints.
struct Ready {
  f4 rest2, share, give, estimate;
  TT_INLINE void Read(const uint8_t* rec, Indices& high) {
    const Records r = Load(rec);
    high = Highest(high, r.indices);
    rest2 = r.rest, share = r.share, give = r.give, estimate = rsqrt(r.rest);
  }
};

// Four constraints (r; next: the records after them, read on the way). tags(D.w) may stop it before anything is written; idle()
// runs beside the estimate of 1/L, when all positions have been read; damped<I>(A', B') and pulled<I>(A, B) take the results.
template <class Tags, class Idle, class Damped, class Pulled>
TT_INLINE bool Four(Ready& r, const uint8_t* next, uint8_t* const* pa, uint8_t* const* pb, int64_t back, const Constants& k, f4 damping, Indices& high,
                    Tags&& tags, Idle&& idle, Damped&& damped, Pulled&& pulled) {
  f4 a[4], b[4], d[4], olda[4], oldb[4], v[4];
  Each<4>([&]<int I>() __attribute__((always_inline)) { a[I] = ld(pa[I]), b[I] = ld(pb[I]), d[I] = sub(a[I], b[I]); });
  const f4 xz0 = Even(d[0], d[1]), xz1 = Even(d[2], d[3]), yw0 = Odd(d[0], d[1]), yw1 = Odd(d[2], d[3]);
  const f4 x = Low(xz0, xz1), z = High(xz0, xz1), y = Low(yw0, yw1);
  if (!tags(High(yw0, yw1))) [[unlikely]] return false;
  const f4 length2 = add(add(mul(x, x), mul(y, y)), mul(z, z));
  const f4 share_a = sub(k.zero, r.share), share_b = sub(k.one, r.share);
  const f4 stiff = Stiffness(r.rest2, r.give, length2, k);
  const f4 ka = mul(share_a, stiff), kb = mul(share_b, stiff);
  const f4 inverse = rsqrt(length2);
  const f4 rest = Length(r.rest2, r.estimate, k);
  Each<4>([&]<int I>() __attribute__((always_inline)) {
    olda[I] = ld(pa[I] + back), oldb[I] = ld(pb[I] + back);
    v[I] = sub(sub(olda[I], a[I]), sub(oldb[I], b[I]));
  });
  idle();
  Each<4>([&]<int I>() __attribute__((always_inline)) { d[I] = mulk<I>(d[I], inverse); });
  const f4 length = rcp(inverse);
  Each<4>([&]<int I>() __attribute__((always_inline)) { v[I] = mul(v[I], d[I]); });
  const f4 g = mul(Sum3(v), damping);
  r.Read(next, high);
  const f4 ga = mul(g, share_a), gb = mul(g, share_b);
  Each<4>([&]<int I>() __attribute__((always_inline)) { damped.template operator()<I>(swap(Move<I>(d[I], ga, olda[I])), swap(Move<I>(d[I], gb, oldb[I]))); });
  const f4 stretch = sub(length, rest);
  const f4 fa = mul(stretch, ka), fb = mul(stretch, kb);
  Each<4>([&]<int I>() __attribute__((always_inline)) { pulled.template operator()<I>(swap(Move<I>(d[I], fa, a[I])), swap(Move<I>(d[I], fb, b[I]))); });
  return true;
}

// Passes from rec on, up to end or to the first with a number among its D.w: returns where it stopped.
[[gnu::noinline]] inline const uint8_t* Passes(Sweep& s, const uint8_t* rec, const uint8_t* end) {
  const Constants k = s.xyz;
  const f4 damping = s.damping;
  const int64_t back = s.old - s.pool;
  uint8_t* const pool = s.pool;
  Indices high = s.high;
  Ready r;
  r.Read(rec, high);
  while (rec != end) {
    const uint8_t* const after = rec + 128;
    const uint8_t* const ahead = after != end ? after : rec;  // nothing is read behind the last record
    prefetch(rec + 384), prefetch(rec + 448);                 // (a fifth of the console's samples stood at the records' loads)
    alignas(16) uint8_t hold[16][16];
    uint8_t *a[8], *b[8];
    const auto particles = [&]<int I>() __attribute__((always_inline)) {
      const uint32_t both = ld32(rec + 16 * I);
      a[I] = First(pool, both), b[I] = Second(pool, both);
    };
    Each<4>([&]<int I>() __attribute__((always_inline)) { particles.template operator()<I>(); });
    f4 w;
    Four(r, rec + 64, a, b, back, k, damping, high, [&](f4 v) __attribute__((always_inline)) { return w = v, true; }, [&]() __attribute__((always_inline)) {},
        [&]<int I>(f4 x, f4 y) __attribute__((always_inline)) { straw(hold[8 + 2 * I], x), straw(hold[9 + 2 * I], y); },
        [&]<int I>(f4 x, f4 y) __attribute__((always_inline)) { straw(hold[2 * I], x), straw(hold[1 + 2 * I], y); });
    Each<4>([&]<int I>() __attribute__((always_inline)) { particles.template operator()<4 + I>(); });
    if (!Four(r, ahead, a + 4, b + 4, back, k, damping, high, [&](f4 v) __attribute__((always_inline)) { return AllNan(w, v); },
        [&]() __attribute__((always_inline)) {
          Each<4>([&]<int I>() __attribute__((always_inline)) { StoreStep(a[I], ldraw(hold[2 * I]), back), StoreStep(b[I], ldraw(hold[1 + 2 * I]), back); });
          Each<4>([&]<int I>() __attribute__((always_inline)) { Store(a[I], ldraw(hold[8 + 2 * I])), Store(b[I], ldraw(hold[9 + 2 * I])); });
        },
        [&]<int I>(f4 x, f4 y) __attribute__((always_inline)) { Store(a[4 + I] + back, x), Store(b[4 + I] + back, y); },
        [&]<int I>(f4 x, f4 y) __attribute__((always_inline)) { Store(a[4 + I], x), Store(b[4 + I], y); })) [[unlikely]]
      break;
    rec = after;
  }
  s.high = high;
  return rec;
}

}  // namespace cloth_823423A8

inline bool n_823423A8(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_823423A8;
  const int32_t count = ctx.r3.s32;
  if (count <= 0) return true;
  // The vectors a step's factors come from: three equal words and w's own. Any other stiffness vector: the copy runs.
  const uint8_t *const one = at(base, 0x825DB920u), *const half = at(base, 0x825DB930u), *const zeros = at(base, 0x82616B30u), *const k = at(base, ctx.r9.u32);
  if (ld32(k) != ld32(k + 4) || ld32(k) != ld32(k + 8)) [[unlikely]] return false;
  ctx.fpscr.enableFlushMode();
  const uint32_t now = ctx.r4.u32, before = ctx.r5.u32;
  const auto word = [&](int i) { return Constants{splat(ldf(one + i)), splat(ldf(half + i)), splat(ldf(zeros + i)), splat(ldf(k + i))}; };
  Sweep s{at(base, now), at(base, before), word(0), word(12), splat(float(ctx.f1.f64)), None()};
  const uint8_t* rec = at(base, ctx.r6.u32);
  const uint8_t* const end = rec + uint64_t((uint32_t(count) + 7u) >> 3) * 128u;
  while ((rec = Passes(s, rec, end)) != end) PassW(s, rec), rec += 128;
  const uint32_t bytes = (Highest(s.high) + 1u) * 16u;
  card(base, now, bytes), card(base, before, bytes);
  return true;
}

}  // namespace tt::native

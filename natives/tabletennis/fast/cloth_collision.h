// tabletennis-nx (2026-12-27): cloth particles against the bodies they hang on: what sub_82339D68 (a capsule) and sub_8233A020
// (a cone with round ends) share. It holds the work of the two functions they call, sub_82339360 (the bounding sphere) and
// sub_82338640 (the push out and the friction), written for eight particles at once.
//
//   cloth (r3):  +8 first particle that may move (those before it are pinned), +28 positions (16 bytes a particle: xyz, w),
//                +36 the positions of the step before, +264 the candidate lists (8 bytes each: address, halfword count),
//                +80 / +96 / +112 friction: the share taken off when nearly at rest, the length taken off when sliding, the
//                squared speed between the two; +320 / +328 / +336 the bodies' motions (4x4), which one a slot has, the slot;
//                +352 a drift taken off the body's motion.
//   shape (r4):  +8 bounding radius, +64 its centre, then the shape's own numbers (n_<ID>.h), each a vector of four equal words.
//   r5 = the list, r6 = a depth allowed (0 in every call seen), r7 = the skin's thickness, r8 = 1 with friction.
//
// The steps, and why they are apart (1184 to 1440 particles a call, a third of them in the sphere, 90 touching):
//   1. Sift: eight particles a pass from memory as it lies (the lists hold 0, 1, 2 ... and are filled up to 32 with their first
//      entry; checked with integer registers beside the vectors). First the sphere for all, and the passes with a hit are noted;
//      then the shape for those. (With a branch on "none in the sphere" and the shape behind it, a quarter of the capsule's time on the
//      console went to that branch: at a body's edge it is wrong as often as not.) The offsets of those that touch go to a list
//      without a branch either. Nothing is written to the guest before it is complete, as in the game, where every test sees the
//      positions from before the call.
//   2. Respond: eight touching particles a pass, in short loops over an array of groups. One loop would be a chain of 400
//      cycles (three square roots and a reciprocal, each an estimate with three steps of refinement) that the core's
//      window of 128 operations cannot see past; cut at the roots and with two halves side by side, it stays busy.
// A particle's result depends on its own two positions alone, so the order does not matter unless a list names one twice:
// then (never seen) the game's own code runs.
//
// The constants are the game's vectors at 0x825DB920 (1, 1, 1, 0), 0x825DB930 (half of it), 0x82629FD0 (infinity) and 0x82616B30 (0,
// written out here). The zero in the fourth lane decides what a particle's w becomes: see Friction::Tag and the shapes' PushW.
#pragma once
#include <algorithm>
#include <type_traits>

namespace tt::native {

namespace cloth_collision {

constexpr uint32_t kMost = 4096;   // entries of a list; the longest seen has 1440
constexpr uint32_t kBatch = 16;    // groups of eight that Respond takes through its loops at once

// ---- eight lanes ----------------------------------------------------------------------------------------------------------------
// Every operation of an f8 is the f4 one twice, side by side: the core has the second to do while the first one's result is on its
// way. An f4 operand is a constant for both halves. + - * round once each, as add, sub and mul.
struct f8 {
  f4 a, b;
};
TT_INLINE f4 low(f4 v) { return v; }
TT_INLINE f4 low(f8 v) { return v.a; }
TT_INLINE f4 high(f4 v) { return v; }
TT_INLINE f4 high(f8 v) { return v.b; }
template <class... T>
concept Wide = (std::is_same_v<T, f8> || ...);
#define TT_WIDE_2(name, f)                 \
  template <class A, class B>              \
    requires Wide<A, B>                    \
  TT_INLINE f8 name(A x, B y) {            \
    return {f(low(x), low(y)), f(high(x), high(y))}; \
  }
#define TT_WIDE_3(name, f)                 \
  template <class A, class B, class C>     \
    requires Wide<A, B, C>                 \
  TT_INLINE f8 name(A x, B y, C z) {       \
    return {f(low(x), low(y), low(z)), f(high(x), high(y), high(z))}; \
  }
using tt::native::band, tt::native::bandn, tt::native::gt, tt::native::madd, tt::native::max, tt::native::nmsub, tt::native::rcp,
    tt::native::rsqrt, tt::native::sel, tt::native::swap;

// a and b the same bits.
TT_INLINE f4 same(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_cmpeq_epi32(simde_mm_castps_si128(a), simde_mm_castps_si128(b))); }
#if defined(__aarch64__)
TT_INLINE uint32x4_t raw(f4 v) { return vreinterpretq_u32_f32(simde__m128_to_neon_f32(v)); }
TT_INLINE f4 mask4(uint32x4_t v) { return simde__m128_from_neon_f32(vreinterpretq_f32_u32(v)); }
// c - a * b, one rounding: vnmsubfp in one instruction instead of three, but for the sign of a zero (and of a NaN). Used
// where that is lost: 1 - v * e2 times something, added to something that is not zero.
TT_INLINE f4 msub(f4 a, f4 b, f4 c) {
  return simde__m128_from_neon_f32(vfmsq_f32(simde__m128_to_neon_f32(c), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b)));
}
// a > b for squares, a not NaN: their bits as whole numbers, at half the cost. (A NaN b is above everything: false.)
TT_INLINE f4 wider(f4 a, f4 b) { return mask4(vcgtq_u32(raw(a), raw(b))); }
// 0 > v, v not NaN. (-0 is not below 0.)
TT_INLINE f4 negative(f4 v) { return mask4(vcgtq_u32(raw(v), vdupq_n_u32(0x80000000u))); }
TT_INLINE bool none(f8 m) {
  const uint32x4_t v = vorrq_u32(raw(m.a), raw(m.b));
  return vgetq_lane_u64(vreinterpretq_u64_u32(vpmaxq_u32(v, v)), 0) == 0;
}
// Bit k = lane k of a mask.
TT_INLINE uint32_t bits(f8 m) {
  const uint16x8_t w = {1, 16, 2, 32, 4, 64, 8, 128};  // trn1 takes a lane of each half in turn
  return vaddvq_u16(vandq_u16(vtrn1q_u16(vreinterpretq_u16_u32(raw(m.a)), vreinterpretq_u16_u32(raw(m.b))), w));
}
#else
TT_INLINE f4 msub(f4 a, f4 b, f4 c) { return sub(c, mul(a, b)); }
// The same whole numbers as on the Switch, so that the PC's tests cover them.
TT_INLINE f4 above(f4 a, f4 b) {
  const i4 top = simde_mm_set1_epi32(int32_t(0x80000000u));
  return simde_mm_castsi128_ps(simde_mm_cmpgt_epi32(simde_mm_xor_si128(simde_mm_castps_si128(a), top), simde_mm_xor_si128(simde_mm_castps_si128(b), top)));
}
TT_INLINE f4 wider(f4 a, f4 b) { return above(a, b); }
TT_INLINE f4 negative(f4 v) { return above(v, splat(-0.0f)); }
TT_INLINE bool none(f8 m) { return !any(bor(m.a, m.b)); }
TT_INLINE uint32_t bits(f8 m) { return tt::native::bits(m.a) | tt::native::bits(m.b) << 4; }
#endif

TT_WIDE_2(operator+, add)
TT_WIDE_2(operator-, sub)
TT_WIDE_2(operator*, mul)
TT_WIDE_2(band, band)
TT_WIDE_2(bandn, bandn)
TT_WIDE_2(same, same)
TT_WIDE_2(gt, gt)
TT_WIDE_2(max, max)
TT_WIDE_2(wider, wider)
TT_WIDE_3(sel, sel)
TT_WIDE_3(madd, madd)
TT_WIDE_3(msub, msub)
TT_WIDE_3(nmsub, nmsub)
TT_INLINE f8 rcp(f8 v) { return {rcp(v.a), rcp(v.b)}; }
TT_INLINE f8 rsqrt(f8 v) { return {rsqrt(v.a), rsqrt(v.b)}; }
TT_INLINE f8 swap(f8 v) { return {swap(v.a), swap(v.b)}; }
TT_INLINE f8 negative(f8 v) { return {negative(v.a), negative(v.b)}; }
// v * k.K and v * k.K + c (one rounding).
template <int K>
TT_INLINE f8 times(f8 v, f4 k) { return {mulk<K>(v.a, k), mulk<K>(v.b, k)}; }
template <int K>
TT_INLINE f8 plus_times(f8 c, f8 v, f4 k) { return {maddk<K>(v.a, k, c.a), maddk<K>(v.b, k, c.b)}; }
template <int K>
TT_INLINE f8 plus_times(f4 c, f8 v, f4 k) { return {maddk<K>(v.a, k, c), maddk<K>(v.b, k, c)}; }
#undef TT_WIDE_2
#undef TT_WIDE_3

// x, y, z of eight particles (T = f8), or a constant's, each in all lanes (T = f4).
template <class T>
struct Vec {
  T x, y, z;
};
using Vec8 = Vec<f8>;
using Point = Vec<f4>;
TT_INLINE Point Splat3(f4 v) { return {lane<0>(v), lane<1>(v), lane<2>(v)}; }
template <class T>
TT_INLINE Vec8 operator-(const Vec8& a, const Vec<T>& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
template <class T>
TT_INLINE Vec8 operator*(const Vec8& a, T b) { return {a.x * b, a.y * b, a.z * b}; }
TT_INLINE f8 dot(const Vec8& a, const Vec8& b) { return (a.x * b.x + a.y * b.y) + a.z * b.z; }
TT_INLINE f8 dot(const Vec8& a, f4 k) { return (times<0>(a.x, k) + times<1>(a.y, k)) + times<2>(a.z, k); }
// from + k * t, one rounding.
template <class T>
TT_INLINE Vec8 Along(const Vec<T>& from, f4 k, f8 t) { return {plus_times<0>(from.x, t, k), plus_times<1>(from.y, t, k), plus_times<2>(from.z, t, k)}; }

// Eight vectors of guest memory by their offsets; w as it lies in memory.
TT_INLINE Vec8 Gather(const uint8_t* p, const uint32_t* o, f8& w) {
  f4 a = ldraw(p + o[0]), b = ldraw(p + o[1]), c = ldraw(p + o[2]), d = ldraw(p + o[3]);
  f4 e = ldraw(p + o[4]), f = ldraw(p + o[5]), g = ldraw(p + o[6]), h = ldraw(p + o[7]);
  transpose(a, b, c, d);
  transpose(e, f, g, h);
  w = {d, h};
  return {{swap(a), swap(e)}, {swap(b), swap(f)}, {swap(c), swap(g)}};
}
// Eight vectors that lie one after another.
TT_INLINE Vec8 Load(const uint8_t* p) {
#if defined(__aarch64__)
  const uint8x16x4_t a = std::bit_cast<uint8x16x4_t>(vld4q_u32(reinterpret_cast<const uint32_t*>(p)));
  const uint8x16x4_t b = std::bit_cast<uint8x16x4_t>(vld4q_u32(reinterpret_cast<const uint32_t*>(p + 64)));
  const auto v = [](uint8x16_t x) { return mask4(vreinterpretq_u32_u8(vrev32q_u8(x))); };
  return {{v(a.val[0]), v(b.val[0])}, {v(a.val[1]), v(b.val[1])}, {v(a.val[2]), v(b.val[2])}};
#else
  const uint32_t o[8] = {0, 16, 32, 48, 64, 80, 96, 112};
  f8 w;
  return Gather(p, o, w);
#endif
}
TT_INLINE void Scatter(uint8_t* p, const uint32_t* o, const Vec8& v, f8 w) {
  f4 a = swap(v.x.a), b = swap(v.y.a), c = swap(v.z.a), d = w.a;
  f4 e = swap(v.x.b), f = swap(v.y.b), g = swap(v.z.b), h = w.b;
  transpose(a, b, c, d);
  transpose(e, f, g, h);
  straw(p + o[0], a), straw(p + o[1], b), straw(p + o[2], c), straw(p + o[3], d);
  straw(p + o[4], e), straw(p + o[5], f), straw(p + o[6], g), straw(p + o[7], h);
}

// All four words of v the same number (no NaN: `wider` and `negative` count on that).
TT_INLINE f4 even(f4 v) { return eq(v, lane<0>(v)); }

// ---- 1. which particles touch the shape ---------------------------------------------------------------------------------------

struct Cloth {
  const uint8_t* list;
  uint8_t* positions;
  const uint8_t* before;
  int32_t first;       // the first particle that may move
  uint32_t entries;    // of the list, a multiple of 32
  f4 centre, reach2;   // the bounding sphere, its radius with the skin squared
};

// For each mask of four lanes: the bytes that bring the set lanes to the front, and how many they are.
struct Packing {
  alignas(16) uint8_t order[16][16];
  uint8_t count[16];
};
inline constexpr Packing kPacking = [] {
  Packing p{};
  for (int m = 0; m < 16; ++m) {
    int n = 0;
    for (int k = 0; k < 4; ++k)
      if (m >> k & 1) {
        for (int b = 0; b < 4; ++b) p.order[m][4 * n + b] = uint8_t(4 * k + b);
        ++n;
      }
    p.count[m] = uint8_t(n);
  }
  return p;
}();
// Four numbers to `to`, those of the mask's lanes first; behind the last of these.
TT_INLINE uint32_t* Keep(uint32_t* to, uint32_t mask, i4 numbers) {
#if defined(__aarch64__)
  const uint8x16_t v = vqtbl1q_u8(vreinterpretq_u8_s64(simde__m128i_to_neon_i64(numbers)), vld1q_u8(kPacking.order[mask]));
  vst1q_u32(to, vreinterpretq_u32_u8(v));
#else
  simde_mm_storeu_si128(to, simde_mm_shuffle_epi8(numbers, simde_mm_loadu_si128(kPacking.order[mask])));
#endif
  return to + kPacking.count[mask];
}

// Eight particles: in the sphere, and in the shape? false: none in the sphere.
template <class Shape>
TT_INLINE bool Test(const Vec8& p, const Point& centre, f4 reach2, const Shape& shape, uint32_t& mask) {
  const Vec8 d = p - centre;
  const f8 near = wider(reach2, dot(d, d));
  if (none(near)) return false;
  mask = bits(band(near, shape.Inside(p)));
  return true;
}

// The list from entry i on, where it does not go on as i, i + 1 ...: the entries equal to its first one are its filling and
// skipped, as there; other particles are brought together eight at a time. Null: a particle may be named twice.
template <class Shape>
[[gnu::noinline]] uint32_t* Rest(const Cloth& c, const Shape& shape, uint32_t i, uint32_t* const from, uint32_t* to) {
  const Point centre = Splat3(c.centre);
  const uint32_t filling = ld32(c.list);
  alignas(16) uint32_t at[8];
  uint32_t m = 0;
  int64_t last = int64_t(i) - 1;
  bool rising = true;
  const auto test = [&](uint32_t lanes) {
    uint32_t mask;
    f8 w;
    if (Test(Gather(c.positions, at, w), centre, c.reach2, shape, mask)) {
      mask &= lanes;
      to = Keep(to, mask & 15u, simde_mm_loadu_si128(at));
      to = Keep(to, mask >> 4, simde_mm_loadu_si128(at + 4));
    }
    m = 0;
  };
  for (; i < c.entries; ++i) {
    const uint32_t k = ld32(c.list + 4 * i);
    if (k == filling && i != 0) continue;
    rising &= int64_t(k) > last;
    last = k;
    if (int32_t(k) < c.first) continue;
    at[m] = k << 4;
    if (++m == 8) test(0xFFu);
  }
  if (m != 0) {
    const uint32_t lanes = (1u << m) - 1u;
    for (uint32_t k = m; k < 8; ++k) at[k] = at[0];
    test(lanes);
  }
  if (rising) [[likely]] return to;
  std::sort(from, to);
  return std::adjacent_find(from, to) == to ? to : nullptr;
}

// The list's entries i .. i + 7 are all its first one: filling, if i is not 0.
TT_INLINE bool Filled(const uint8_t* list, uint32_t i) {
  const auto pair = [&](uint32_t k) {
    uint64_t v;
    std::memcpy(&v, list + 4 * i + 8 * k, 8);
    return v;
  };
  uint32_t first;
  std::memcpy(&first, list, 4);
  const uint64_t v = first | uint64_t(first) << 32;
  return ((pair(0) ^ v) | (pair(1) ^ v) | (pair(2) ^ v) | (pair(3) ^ v)) == 0;
}

// The list's entries i .. i + 7 (i a multiple of 8) are the numbers i .. i + 7.
TT_INLINE bool Counts(const uint8_t* list, uint32_t i) {
  const auto pair = [&](uint32_t k) {
    uint64_t v;
    std::memcpy(&v, list + 4 * i + 8 * k, 8);
    return v;
  };
  uint64_t v = __builtin_bswap32(i);
  v |= v << 32;
  return (((pair(0) ^ 0x0100000000000000ull) ^ v) | ((pair(1) ^ 0x0300000002000000ull) ^ v) | ((pair(2) ^ 0x0500000004000000ull) ^ v) |
          ((pair(3) ^ 0x0700000006000000ull) ^ v)) == 0;
}

// The offsets (index * 16) of the particles that touch, in the list's order; behind the last one. Null as Rest.
template <class Shape>
TT_INLINE uint32_t* Sift(const Cloth& c, const Shape& shape, uint32_t* const from) {
  const Point centre = Splat3(c.centre);
  const f4 reach2 = c.reach2;
  const uint8_t* const list = c.list;
  const uint32_t entries = c.entries, pinned = c.first > 0 ? std::min(uint32_t(c.first), entries) & ~7u : 0u;
  uint32_t* to = from;
  uint32_t i = 0;
  while (i < pinned && Counts(list, i)) i += 8;
  if (i == pinned) {
    const uint8_t* p = c.positions + 16 * i;
    uint32_t hit[kMost / 8 + 1], hits = 0;  // the passes with a particle in the sphere: i, and which of the eight
    for (; i < entries && Counts(list, i); i += 8, p += 128) {
      prefetch(p + 512), prefetch(p + 576);
      prefetch(list + 4 * i + 256);  // read by Counts alone, half a line a pass: a quarter of the console's samples stood there
      const Vec8 d = Load(p) - centre;
      const uint32_t mask = bits(wider(reach2, dot(d, d)));
      hit[hits] = i << 8 | mask;
      hits += mask != 0;
    }
    for (uint32_t k = 0; k < hits; ++k) {
      const uint32_t first = hit[k] >> 8, mask = hit[k] & bits(shape.Inside(Load(c.positions + 16 * first)));
      const i4 at = simde_mm_set1_epi32(int32_t(16 * first));
      to = Keep(to, mask & 15u, simde_mm_add_epi32(at, simde_mm_setr_epi32(0, 16, 32, 48)));
      to = Keep(to, mask >> 4 & 15u, simde_mm_add_epi32(at, simde_mm_setr_epi32(64, 80, 96, 112)));
    }
  }
  while (i != 0 && i < entries && Filled(list, i)) i += 8;
  if (i < entries) {
    to = Rest(c, shape, i, from, to);
    if (!to) [[unlikely]] return nullptr;
  }
  // Pinned particles of the pass with the first free one: at most seven.
  uint32_t skip = 0;
  while (from + skip != to && int32_t(from[skip] >> 4) < c.first) ++skip;
  if (skip != 0) [[unlikely]] {
    std::memmove(from, from + skip, size_t(to - from - skip) * 4);
    to -= skip;
  }
  return to;
}

// ---- 2. the response -----------------------------------------------------------------------------------------------------------

// Eight particles that touch, between the loops of Respond.
struct Contact {
  Vec8 p;       // position, then the pushed one
  Vec8 n;       // from the axis to the particle, then the normal, then the tangential motion
  f8 square;    // a squared length on its way to a root
  f8 length;
  f8 depth;     // how far to push out; with friction then the motion along the normal
  f8 extra[2];  // the shape's
};

// The game's own, from the image: read, not written out here, so that they stay in registers.
struct Constants {
  f4 one, half, infinity;
  explicit Constants(uint8_t* base) : one(splat(ldf(at(base, 0x825DB920u)))), half(splat(ldf(at(base, 0x825DB930u)))), infinity(splat(ldf(at(base, 0x82629FD0u)))) {}
};
// To memory lane by lane: as whole structures GCC stores them twice.
TT_INLINE void Put(Vec8& to, const Vec8& v) { to.x.a = v.x.a, to.x.b = v.x.b, to.y.a = v.y.a, to.y.b = v.y.b, to.z.a = v.z.a, to.z.b = v.z.b; }
// 1 / sqrt(v), 0 for a zero.
TT_INLINE f8 RootEstimate(f8 v, const Constants& k) {
  const f8 e = rsqrt(v);
  return bandn(e, same(e, k.infinity));
}
// |v| of |v|2, with the game's own step after the estimate.
TT_INLINE f8 Root(f8 v, const Constants& k) {
  const f8 e = RootEstimate(v, k);
  return v * madd(msub(v, e * e, k.one), e * k.half, e);
}
TT_INLINE f8 Reciprocal(f8 v, const Constants& k) {
  const f8 e = rcp(v);
  return madd(e, msub(e, v, k.one), e);
}
TT_INLINE void Roots(Contact* c, uint32_t groups, const Constants& k) {
  for (uint32_t i = 0; i < groups; ++i) c[i].length = Root(c[i].square, k);
}

// The friction of a pushed particle against the body's own motion:
//   motion   = (p - before) - ((p - M p) - drift),      its part along the normal taken out: t
//   p       -= |t|2 < slow ? t * rest : t * (slide / |t|)      where the motion went into the body, else nothing
struct Friction {
  f4 row[4], rest, slide, slow, drift, w;

  Friction(uint8_t* base, uint32_t cloth) {
    const uint32_t slot = ld32(at(base, ld32(at(base, cloth + 328u)) + (ld32(at(base, cloth + 336u)) << 2)));
    const uint32_t motion = ld32(at(base, cloth + 320u)) + (slot << 6);
    for (uint32_t i = 0; i < 4; ++i) row[i] = ld(at(base, motion + 16u * i));
    rest = ld(at(base, cloth + 80u)), slide = ld(at(base, cloth + 96u)), slow = ld(at(base, cloth + 112u)), drift = ld(at(base, cloth + 352u));
    w = Tag(rest);
  }
  // A particle's w. In the fourth lane the game takes rest.w * t.w (`slow` counts as 1 there, |t|2 as 0) times 0 off w:
  // -(rest.w * t.w * 0 - w). rest.w is a NaN, so w becomes that NaN, quiet and with its sign turned, whatever it was.
  static f4 Tag(f4 rest) {
    return swap(splat(std::bit_cast<float>((std::bit_cast<uint32_t>(get<3>(rest)) | 0x00400000u) ^ 0x80000000u)));
  }
  static bool Tagged(uint8_t* base, uint32_t cloth) { return (ld32(at(base, cloth + 92u)) & 0x7FFFFFFFu) > 0x7F800000u; }

  TT_INLINE void Tangents(Contact* c, const uint32_t* offset, const uint8_t* before, uint32_t groups) const {
    const f4 r0 = row[0], r1 = row[1], r2 = row[2];
    const Point r3 = Splat3(row[3]), d = Splat3(drift);
    for (uint32_t i = 0; i < groups; ++i, ++c, offset += 8) {
      const Vec8 p = c->p, n = c->n;
      const Vec8 carried = {(times<0>(p.x, r0) + times<0>(p.y, r1)) + (times<0>(p.z, r2) + r3.x),
                            (times<1>(p.x, r0) + times<1>(p.y, r1)) + (times<1>(p.z, r2) + r3.y),
                            (times<2>(p.x, r0) + times<2>(p.y, r1)) + (times<2>(p.z, r2) + r3.z)};
      f8 w;
      const Vec8 motion = (p - Gather(before, offset, w)) - ((p - carried) - d);
      const f8 along = dot(motion, n);
      const Vec8 t = motion - n * along;
      Put(c->n, t);
      c->depth = along;
      c->square = dot(t, t);
    }
  }
  TT_INLINE void Apply(const Contact* c, const uint32_t* offset, uint8_t* positions, uint32_t groups, const Constants& k) const {
    const f4 rest_ = rest, slide_ = slide, tag = w;
    const Point still = Splat3(slow);
    for (uint32_t i = 0; i < groups; ++i, ++c, offset += 8) {
      const f8 into = band(gt(zero(), c->depth), k.one), inverse = Reciprocal(c->length, k), square = c->square;
      const Vec8 t = c->n, p = c->p;
      const f8 x = sel(gt(still.x, square), times<0>(t.x, rest_), times<0>(t.x, slide_) * inverse);
      const f8 y = sel(gt(still.y, square), times<1>(t.y, rest_), times<1>(t.y, slide_) * inverse);
      const f8 z = sel(gt(still.z, square), times<2>(t.z, rest_), times<2>(t.z, slide_) * inverse);
      Scatter(positions, offset, {nmsub(x, into, p.x), nmsub(y, into, p.y), nmsub(z, into, p.z)}, {tag, tag});
    }
  }
};

// Without friction (the first step after a reset): pushed out only, and w goes along: the shape computes all four.
template <class Shape>
[[gnu::noinline]] void Free(const Shape& shape, const Cloth& cloth, const Constants& k, const uint32_t* offset, uint32_t groups) {
  for (uint32_t i = 0; i < groups; ++i, offset += 8) {
    f8 w;
    Contact c;
    c.p = Gather(cloth.positions, offset, w);
    shape.Reach(c, c.p);
    c.length = Root(c.square, k);
    w = shape.PushW(c, swap(w), k);
    shape.Push(&c, 1, k);
    Scatter(cloth.positions, offset, c.p, swap(w));
  }
}

template <class Shape>
[[gnu::noinline]] void Respond(const Shape& shape_, const Cloth& cloth, const Friction& friction_, const Constants& k_, const uint32_t* offset, uint32_t groups) {
  const Shape shape = shape_;
  const Friction friction = friction_;
  const Constants k = k_;
  uint8_t* const positions = cloth.positions;
  const uint8_t* const before = cloth.before;
  Contact contact[kBatch];
  for (; groups != 0;) {
    const uint32_t n = std::min(groups, kBatch);
    for (uint32_t i = 0; i < n; ++i) {
      f8 w;
      const Vec8 at = Gather(positions, offset + 8 * i, w);
      Put(contact[i].p, at);
      shape.Reach(contact[i], at);
    }
    Roots(contact, n, k);
    shape.Push(contact, n, k);
    friction.Tangents(contact, offset, before, n);
    Roots(contact, n, k);
    friction.Apply(contact, offset, positions, n, k);
    offset += 8 * n, groups -= n;
  }
}

// The whole call. false: nothing written, the game's own code runs. That is for what no call has shown: a list of more than
// kMost entries or with a particle in it twice, addresses off the 16 bytes, a number of the shape whose four words differ or that is
// not finite, friction whose fourth word is no NaN.
template <class Shape>
[[gnu::noinline]] bool Collide(PPCContext& ctx, uint8_t* base, uint32_t entry, uint32_t count) {
  const uint32_t cloth = ctx.r3.u32, shape_at = ctx.r4.u32, allowed_at = ctx.r6.u32, skin_at = ctx.r7.u32;
  const uint32_t list = ld32(at(base, entry)), positions = ld32(at(base, cloth + 28u)), before = ld32(at(base, cloth + 36u));
  const uint32_t entries = (count + 31u) & ~31u;
  if (((cloth | shape_at | allowed_at | skin_at | positions | before) & 15u) != 0 || entries > kMost) [[unlikely]] return false;
  const bool friction = (ctx.r8.u32 & 0xFFFFu) == 1u;
  const uint8_t* const s = at(base, shape_at);
  const f4 skin = ld(at(base, skin_at)), allowed = ld(at(base, allowed_at));
  f4 sound = band(even(skin), even(allowed));  // and no NaN
  ctx.fpscr.enableFlushMode();
  const Shape shape(s, skin, allowed, sound);
  const f4 reach = add(splat(ldf(s + 8)), skin);
  if (!all(band(sound, eq(reach, reach)))) [[unlikely]] return false;

  const Cloth c{at(base, list), at(base, positions), at(base, before), int32_t(ld32(at(base, cloth + 8u))), entries, ld(s + 64), mul(reach, reach)};
  alignas(16) uint32_t offset[kMost + 8];  // Keep and the filling write up to eight behind the last
  uint32_t* const end = Sift(c, shape, offset);
  if (!end) [[unlikely]] return false;
  if (end == offset) return true;
  if (friction && !Friction::Tagged(base, cloth)) [[unlikely]] return false;

  const uint32_t low = offset[0], high = end[-1], groups = (uint32_t(end - offset) + 7u) >> 3;
  for (uint32_t k = 0; k < 7; ++k) end[k] = high;  // the last group's empty lanes: the last particle again
  if (friction) [[likely]]
    Respond(shape, c, Friction(base, cloth), Constants(base), offset, groups);
  else
    Free(shape, c, Constants(base), offset, groups);
  card(base, positions + low, high - low + 16u);
  return true;
}

// Most calls have an empty list (this body is not near that cloth): nothing but these three loads for them.
template <class Shape>
TT_INLINE bool Run(PPCContext& ctx, uint8_t* base) {
  const uint32_t entry = ld32(at(base, ctx.r3.u32 + 264u)) + (ctx.r5.u32 << 3);
  const uint32_t count = ld16(at(base, entry + 4u));
  if (count == 0) return true;
  return Collide<Shape>(ctx, base, entry, count);
}

}  // namespace cloth_collision

}  // namespace tt::native

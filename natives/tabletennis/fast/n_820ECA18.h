// sub_820ECA18 - a deformed mesh's normals and tangents, made anew each frame: the net, the players' shirts.
//
//   r3 = the mesh: +0 its buffers (words: up to four vertex buffers, then their index buffers), +37 = 1 when they take turns
//   (which one: 0x82616728). Vertex buffer: +0 vertices, +8 format, +20 weld table, +28 data, +212 stride, +219 locked.
//   Index buffer: +0 indices, +16 data (halfwords, three a triangle), +20 locked.
//   A vertex: +0 position (xyz, w), +16 normal (xyzw), +32 tangent (xyz, w = the binormal's side), +48 texture coordinate (u, v).
//   The weld table: for each vertex a list of the others at the same place (a seam of the texture), 8 bytes: address, count.
//
// For a triangle a, b, c with E1 = Pb - Pa, E2 = Pc - Pa and (u1, v1), (u2, v2) the same edges of the texture (0 - u, 1 - v):
//     n = E1 x E2                 added to the normals of a, b, c and of all vertices welded to them
//     r = 1 / (u1 v2 - u2 v1)
//     s = (E1 v2 - E2 v1) r,   t = (E2 u1 - E1 u2) r          added to the tangents and binormals of a, b, c
// Then for a vertex: N = |sum n|, T = |S - N (N . S)|, side = (sum t) . (N x S) < 0 ? 1 : -1; N and (T, side) go into the
// vertex buffer. A vertex whose S is zero takes the Y axis (X where N.y >= pi / 2: never). The game leaves the last
// triangle out (its loop ends one early); so does this.
//
// How it is done here:
//  - One record of 64 bytes, a cache line, for a vertex, in the host's byte order: P = (y, z, x, y) of the position, Q =
//    (u, x, v, w), then the sums V = (S.y, T.y, S.x, T.x) and U = (S.z, T.z), then where its normals are summed. The lanes are
//    chosen so that an edge and its texture edge come of the same two subtractions, the edge's rotation (z, x, y, w), which the
//    cross product needs, is one trn2 of the two, and both tangents go into the sums with one and a half additions. A triangle
//    works on whole vectors, nothing is transposed.
//  - Four triangles at a time: their four determinants first, for one division, which is done by the time the edges are.
//  - Welded vertices have the same sum of normals: it is kept once a place (rep: vertex -> its place), where the game
//    follows two pointers and adds to each. That needs lists that agree with each other, which is checked while they are read.
//  - The vertices are finished a component a vector, sixteen normals and then twice eight tangents at a time: several fours
//    whose operations alternate, for the chain through a square root is longer than what the core looks ahead.
//  - The game normalizes the binormal too and takes the side from B . (T x N), with B = +-|N x S|. T x N is -(N x S) / |T| but
//    for the rounding, so the side is the sign B was given, as long as N is a unit vector and T no rounding error itself.
//    Checked for each four (usual): |sum n|2 and |T|2 in 2^-60 .. 2^60 and |N . S| < 1024 |T|, a thousand times the errors'
//    size. Else, and for the last vertices (less than sixteen), they are done to the letter (Any).
//  - The records lie where the game has its five arrays: on the dead part of the guest's stack, 80 bytes a vertex.
//
// N's fourth lane is a sum too, of a.w b.w - b.w a.w (nothing, or a rounding error, or a NaN), and lies in the vertex after all.
// The shirts' w is their y, the net's one NaN everywhere: then it comes along free of cost, with y for the factor in the first
// product. Gather sees whether that holds for the mesh; if not (never seen), Fourth makes this lane anew.
//
// Exact but for one thing: where a component of a triangle's normal is zero its sign may differ on the Switch. That can only be
// seen where a sum of normals has itself become -0, that is, from numbers below 1e-38.
//
// Left to the copy (never seen): packed normals or tangents, other places of the vertex's fields, more than 4096 vertices, weld
// lists of more than eight or that contradict each other, an index past the end, a vertex buffer that is not locked.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// one mesh 468,896 cycles against 102,028 (22 %).
#pragma once
#include <utility>

REX_EXTERN(sub_82158FD0);  // locks an index buffer (r3): its +16, +20

namespace tt::native {

namespace mesh_820ECA18 {

constexpr uint32_t kMost = 4096;
constexpr uint32_t kRecord = 64;  // P, Q, V, U, the place of the normals' sum

// ---- what tt_simd.h does not have -------------------------------------------------------------------------------------
// On the A57 a float operation on four lanes takes both vector pipes, on two lanes one; trn, ext, rev one; uzp and zip three.
#if defined(__aarch64__)
using f2 = float32x2_t;
TT_INLINE f4 F(float32x4_t v) { return simde__m128_from_neon_f32(v); }
TT_INLINE float32x4_t N(f4 v) { return simde__m128_to_neon_f32(v); }
TT_INLINE uint32x4_t U(f4 v) { return vreinterpretq_u32_f32(N(v)); }
TT_INLINE f4 trn1(f4 a, f4 b) { return F(vtrn1q_f32(N(a), N(b))); }         // a0 b0 a2 b2
TT_INLINE f4 trn2(f4 a, f4 b) { return F(vtrn2q_f32(N(a), N(b))); }         // a1 b1 a3 b3
// The compiler writes these two as zip1 / zip2 .2d, which do the same and take three slots.
TT_INLINE f4 low(f4 a, f4 b) {  // a0 a1 b0 b1
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return F(r);
}
TT_INLINE f4 high(f4 a, f4 b) {  // a2 a3 b2 b3
  float32x4_t r;
  __asm__("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(N(a)), "w"(N(b)));
  return F(r);
}
TT_INLINE void put(uint8_t* p, f4 v) { __asm__("st1 {%1.4s}, %0" : "=Q"(*reinterpret_cast<char(*)[16]>(p)) : "w"(N(v))); }  // straw: str q costs one slot more
TT_INLINE uint8_t* record(uint8_t* rec, uint64_t v) {  // rec + 64 * v: one operation of the multiplier's pipe, which idles
  uint8_t* p;
  __asm__("add %0, %1, %2, lsl #6" : "=r"(p) : "r"(rec), "r"(v));
  return p;
}
template <int K>
TT_INLINE f4 turn(f4 v) { return F(vextq_f32(N(v), N(v), K)); }             // from lane K on, round
TT_INLINE f2 second(f4 a, f4 b) { return vtrn2_f32(vget_low_f32(N(a)), vget_low_f32(N(b))); }  // a1 b1
TT_INLINE f4 fnms(f4 a, f4 b, f4 c) { return F(vfmsq_f32(N(c), N(a), N(b))); }  // nmsub but for the sign of a zero result
template <int K>
TT_INLINE f2 mulk2(f2 a, f4 v) { return vmul_laneq_f32(a, N(v), K); }
TT_INLINE void add2(uint8_t* p, f2 v) { vst1_u8(p, vreinterpret_u8_f32(vadd_f32(vreinterpret_f32_u8(vld1_u8(p)), v))); }
TT_INLINE f4 pair(const uint8_t* p, const uint8_t* q) {
  return F(vreinterpretq_f32_u8(vreinterpretq_u8_u64(vld1q_lane_u64(reinterpret_cast<const uint64_t*>(q), vreinterpretq_u64_u8(vcombine_u8(vld1_u8(p), vdup_n_u8(0))), 1))));
}
// (0, u, 0, v): flip - the two big-endian words at p.
TT_INLINE f4 texture(const uint8_t* p, f4 flip) {
  const float32x2_t uv = vsub_f32(vget_low_f32(N(flip)), vreinterpret_f32_u8(vrev32_u8(vld1_u8(p))));
  return F(vreinterpretq_f32_u64(vshll_n_u32(vreinterpret_u32_f32(uv), 32)));
}
// Four vertices with |sum n|2 (n2) and |T|2 (t2) in 2^-60 .. 2^60, t2 more than 2^-20 of (N . S)2: in the bits, a square being
// positive. n2 matters because N is a unit vector only then: the step loses its x x where n2 is near the largest number.
TT_INLINE f4 usual(f4 n2, f4 t2, f4 along) {
  const uint32x4_t from = vdupq_n_u32(67u << 23);
  const uint32x4_t in = vcgeq_u32(vdupq_n_u32(120u << 23), vmaxq_u32(vsubq_u32(U(n2), from), vsubq_u32(U(t2), from)));
  const uint32x4_t off = vcgeq_u32(vaddq_u32(U(t2), vdupq_n_u32(20u << 23)), U(mul(along, along)));
  return F(vreinterpretq_f32_u32(vandq_u32(in, off)));
}
TT_INLINE void clear(uint8_t* p) { __asm__("dc zva, %1" : "=m"(*reinterpret_cast<char(*)[64]>(p)) : "r"(p)); }  // 64 bytes, aligned
TT_INLINE uint64_t halves(const uint8_t* p) {  // four big-endian halfwords, the first in the low bits
  uint64_t v;
  std::memcpy(&v, p, 8);
  return ((v >> 8) & 0x00FF00FF00FF00FFull) | ((v & 0x00FF00FF00FF00FFull) << 8);
}
TT_INLINE uint32_t highest(const uint8_t* p, uint32_t n) {  // the largest of n big-endian halfwords
  uint16x8_t m = vdupq_n_u16(0);
  uint32_t i = 0;
  for (; i + 16 <= n; i += 16, p += 32) {
    const uint16x8_t a = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(p))), b = vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(p + 16)));
    m = vmaxq_u16(m, vmaxq_u16(a, b));
  }
  uint32_t top = vmaxvq_u16(m);
  for (; i < n; ++i, p += 2) top = ld16(p) > top ? ld16(p) : top;
  return top;
}
#else
struct f2 {
  f4 v;  // lanes 0 and 1
};
TT_INLINE f4 trn1(f4 a, f4 b) { return simde_mm_unpacklo_ps(simde_mm_shuffle_ps(a, a, 0x08), simde_mm_shuffle_ps(b, b, 0x08)); }
TT_INLINE f4 trn2(f4 a, f4 b) { return simde_mm_unpacklo_ps(simde_mm_shuffle_ps(a, a, 0x0D), simde_mm_shuffle_ps(b, b, 0x0D)); }
TT_INLINE void put(uint8_t* p, f4 v) { straw(p, v); }
TT_INLINE uint8_t* record(uint8_t* rec, uint64_t v) { return rec + 64 * v; }
TT_INLINE f4 low(f4 a, f4 b) { return simde_mm_movelh_ps(a, b); }
TT_INLINE f4 high(f4 a, f4 b) { return simde_mm_movehl_ps(b, a); }
template <int K>
TT_INLINE f4 turn(f4 v) { return simde_mm_shuffle_ps(v, v, (K | ((K + 1) & 3) << 2 | ((K + 2) & 3) << 4 | ((K + 3) & 3) << 6)); }
TT_INLINE f2 second(f4 a, f4 b) { return {trn2(a, b)}; }
TT_INLINE f4 fnms(f4 a, f4 b, f4 c) { return nmsub(a, b, c); }
template <int K>
TT_INLINE f2 mulk2(f2 a, f4 v) { return {mul(a.v, lane<K>(v))}; }
TT_INLINE f4 ld2(const uint8_t* p) { return simde_mm_castsi128_ps(simde_mm_loadl_epi64(reinterpret_cast<const i4*>(p))); }
TT_INLINE void add2(uint8_t* p, f2 v) { simde_mm_storel_epi64(reinterpret_cast<i4*>(p), simde_mm_castps_si128(add(ld2(p), v.v))); }
TT_INLINE f4 pair(const uint8_t* p, const uint8_t* q) { return simde_mm_movelh_ps(ld2(p), ld2(q)); }
TT_INLINE f4 texture(const uint8_t* p, f4 flip) { return simde_mm_unpacklo_ps(zero(), sub(flip, swap(ld2(p)))); }
TT_INLINE f4 usual(f4 n2, f4 t2, f4 along) {
  const auto in = [](f4 v) { return band(ge(v, splat(0x1p-60f)), ge(splat(0x1p60f), v)); };
  return band(band(in(n2), in(t2)), ge(mul(t2, splat(0x1p20f)), mul(along, along)));
}
TT_INLINE void clear(uint8_t* p) { std::memset(p, 0, 64); }
TT_INLINE uint64_t halves(const uint8_t* p) { return uint64_t(ld16(p)) | uint64_t(ld16(p + 2)) << 16 | uint64_t(ld16(p + 4)) << 32 | uint64_t(ld16(p + 6)) << 48; }
TT_INLINE uint32_t highest(const uint8_t* p, uint32_t n) {
  uint32_t top = 0;
  for (uint32_t i = 0; i < n; ++i) top = ld16(p + 2 * i) > top ? ld16(p + 2 * i) : top;
  return top;
}
#endif

// Which lanes of a sum are negative. The compiler makes a - b < 0 to a < b, which is not the same where a - b is so small that it
// is flushed to zero: it must not see where v comes from. No instruction comes of it.
TT_INLINE f4 negative(f4 v) {
#if defined(__aarch64__)
  float32x4_t r = N(v);
  __asm__("" : "+w"(r));
  return gt(zero(), F(r));
#else
  __asm__("" : "+x"(v));
  return gt(zero(), v);
#endif
}

// tt_simd.h's transpose with the cheap forms.
TT_INLINE void flipped(f4& a, f4& b, f4& c, f4& d) {
  const f4 p = trn1(a, b), q = trn2(a, b), r = trn1(c, d), s = trn2(c, d);
  a = low(p, r), b = low(q, s), c = high(p, r), d = high(q, s);
}

// ---- the weld table ------------------------------------------------------------------------------------------------------
// rep: the place a vertex sums its normals in, as an offset: 16 * the lowest vertex welded to it. Its own to begin with.
// One vertex with a list; the vertices come in their order. False: the lists contradict each other (each of a group must name
// exactly the others).
TT_INLINE bool Weld(uint8_t* base, const uint8_t* table, uint32_t v, uint32_t n, uint16_t* rep) {
  const uint32_t others = ld16(table + 8 * v + 4), place = rep[v];
  const uint8_t* list = at(base, ld32(table + 8 * v));
  if (others > 8) return false;
  uint32_t seen[8];
  for (uint32_t i = 0; i < others; ++i) {
    const uint32_t k = seen[i] = ld32(list + 4 * i);
    if (k >= n) return false;
    if (place == 16 * v) {  // the lowest of its group: the others, higher and still their own, join it
      if (k <= v || rep[k] != 16 * k || ld16(table + 8 * k + 4) != others) return false;
      rep[k] = uint16_t(place);
    } else {  // it has joined, with as many others as the lowest has: they must be of the same group, each once
      if (k == v || rep[k] != place) return false;
      for (uint32_t j = 0; j < i; ++j)
        if (seen[j] == k) return false;
    }
  }
  return true;
}

[[gnu::noinline]] inline bool Places(uint8_t* base, const uint8_t* welds, uint32_t n, uint16_t* rep) {
  i4 own = simde_mm_setr_epi16(0, 16, 32, 48, 64, 80, 96, 112);
  for (uint32_t v = 0; v < n; v += 8, own = simde_mm_add_epi16(own, simde_mm_set1_epi16(128)))
    simde_mm_storeu_si128(reinterpret_cast<i4*>(rep + v), own);
  if (!welds) return true;
  const uint8_t* table = at(base, ld32(welds));
  for (uint32_t v = 0; v < n; v += 4) {  // most have none: four counts at once
    const uint32_t end = n - v < 4 ? n : v + 4;
    if (end == v + 4) {
      uint64_t e[4];
      std::memcpy(e, table + 8 * v, 32);
      if (((e[0] | e[1] | e[2] | e[3]) & 0x0000FFFF00000000ull) == 0) continue;
    }
    for (uint32_t k = v; k < end; ++k)
      if (ld16(table + 8 * k + 4) && !Weld(base, table, k, n, rep)) return false;
  }
  return true;
}

// ---- the records ---------------------------------------------------------------------------------------------------------
constexpr int kP = -32, kQ = -16, kV = 0, kU = 16, kPlace = 24;  // from the record's middle

TT_INLINE uint8_t* Sum(const uint8_t* mid) {  // where the vertex's normals are summed
  uint8_t* p;
  std::memcpy(&p, mid + kPlace, sizeof p);
  return p;
}

// Lane 3 of the result: 0 if every vertex has the wanted w (kTag: that of `like`, else its own y).
template <bool kTag>
TT_INLINE f4 Gather(const uint8_t* vertex, uint32_t stride, uint32_t n, uint8_t* rec, uint8_t* sums, const uint16_t* rep, f4 flip, f4 like) {
  f4 other = zero();
  for (uint32_t v = 0; v < n; ++v, vertex += stride, rec += kRecord) {
    prefetch(vertex + 6 * stride);
    uint8_t* const place = sums + rep[v];
    clear(rec);
    const f4 p = ld(vertex);                                                             // x y z w
    const f4 a = low(turn<1>(p), p);                                                     // y z x y
    const f4 b = trn2(texture(vertex + 48, flip), low(turn<3>(p), turn<2>(p)));  // u x v w
    other = bor(other, bxor(kTag ? like : a, b));
    straw(rec, a), straw(rec + 16, b);
    std::memcpy(rec + 32 + kPlace, &place, sizeof place);
  }
  return other;
}

// ---- the triangles ---------------------------------------------------------------------------------------------------------
struct Triangle {
  uint8_t *a, *b, *c;  // the records' V
  f4 g1, g2;           // the edges of the texture: u (x) v (w)
  f4 v;                // times the determinant: S.y T.y S.x T.x
  f2 u;                // S.z T.z
};

TT_INLINE void Corners(Triangle& k, uint8_t* mid, uint32_t a, uint32_t b, uint32_t c) {
  k.a = record(mid, a), k.b = record(mid, b), k.c = record(mid, c);
  const f4 qa = ldraw(k.a + kQ);
  k.g1 = sub(ldraw(k.b + kQ), qa), k.g2 = sub(ldraw(k.c + kQ), qa);
}

// 1 / the determinants, one Newton step past the estimate, as there.
TT_INLINE f4 Inverse(const Triangle& a, const Triangle& b, const Triangle& c, const Triangle& d, f4 one) {
  const f4 ab1 = trn1(a.g1, b.g1), cd1 = trn1(c.g1, d.g1), ab2 = trn1(a.g2, b.g2), cd2 = trn1(c.g2, d.g2);  // u u v v
  const f4 det = sub(mul(low(ab1, cd1), high(ab2, cd2)), mul(low(ab2, cd2), high(ab1, cd1)));
  const f4 r = rcp(det);
  return madd(r, nmsub(r, det, one), r);
}

TT_INLINE void Add(uint8_t* p, f4 v) { put(p, add(ldraw(p), v)); }

// The normal, to its three places, and the two tangents but for the determinant.
TT_INLINE void Edges(Triangle& k) {
  const f4 pa = ldraw(k.a + kP);
  const f4 e1 = sub(ldraw(k.b + kP), pa), e2 = sub(ldraw(k.c + kP), pa);  // y z x y
  const f4 r1 = trn2(e1, k.g1), r2 = trn2(e2, k.g2);            // z x y w
  const f4 n = fnms(e2, r1, mul(r2, e1));                       // x y z w
  Add(Sum(k.a), n), Add(Sum(k.b), n), Add(Sum(k.c), n);
  const f4 s = sub(mulk<2>(e1, k.g2), mulk<2>(e2, k.g1)), t = sub(mulk<0>(e2, k.g1), mulk<0>(e1, k.g2));
  k.v = trn1(s, t), k.u = second(s, t);
}

// The tangents to the three vertices; the triangle's 1 / determinant is r's lane K.
template <int K>
TT_INLINE void Spread(const Triangle& k, f4 r) {
  const f4 v = mulk<K>(k.v, r);
  const f2 u = mulk2<K>(k.u, r);
  Add(k.a + kV, v), add2(k.a + kU, u);
  Add(k.b + kV, v), add2(k.b + kU, u);
  Add(k.c + kV, v), add2(k.c + kU, u);
}

TT_INLINE void Triangles(const uint8_t* index, uint32_t count, uint8_t* mid) {
  const f4 one = splat(1.0f);
  Triangle a, b, c, d;
  for (; count >= 4; count -= 4, index += 24) {
    const uint64_t i = halves(index), j = halves(index + 8), k = halves(index + 16);
    Corners(a, mid, uint16_t(i), uint16_t(i >> 16), uint16_t(i >> 32));
    Corners(b, mid, uint16_t(i >> 48), uint16_t(j), uint16_t(j >> 16));
    Corners(c, mid, uint16_t(j >> 32), uint16_t(j >> 48), uint16_t(k));
    Corners(d, mid, uint16_t(k >> 16), uint16_t(k >> 32), uint16_t(k >> 48));
    const f4 r = Inverse(a, b, c, d, one);
    Edges(a), Edges(b), Edges(c), Edges(d);
    Spread<0>(a, r), Spread<1>(b, r), Spread<2>(c, r), Spread<3>(d, r);
  }
  for (; count; --count, index += 6) {
    Corners(a, mid, ld16(index), ld16(index + 2), ld16(index + 4));
    Edges(a);
    Spread<0>(a, Inverse(a, a, a, a, one));
  }
}

// The normals' fourth lane alone, for a mesh whose w is neither its y nor one NaN (Triangles makes it with y for a factor).
[[gnu::noinline, gnu::cold]] inline void Fourth(const uint8_t* index, uint32_t count, uint8_t* mid, uint8_t* sums, uint32_t n) {
  for (uint32_t v = 0; v < n; ++v) std::memset(sums + 16 * v + 12, 0, 4);
  const auto w = [&](uint32_t v) {
    float f;
    std::memcpy(&f, mid + size_t(v) * kRecord + kQ + 12, 4);
    return splat(f);
  };
  for (; count; --count, index += 6) {
    const uint32_t v[3] = {ld16(index), ld16(index + 2), ld16(index + 4)};
    const f4 e1 = sub(w(v[1]), w(v[0])), e2 = sub(w(v[2]), w(v[0]));
    const f4 more = nmsub(e2, e1, mul(e2, e1));
    for (const uint32_t k : v) {
      uint8_t* p = Sum(mid + size_t(k) * kRecord) + 12;
      float f;
      std::memcpy(&f, p, 4);
      f = get<0>(add(splat(f), more));
      std::memcpy(p, &f, 4);
    }
  }
}

// ---- the vertices -----------------------------------------------------------------------------------------------------------
// Four vertices, a component a vector: the sums, and what goes into the vertex buffer.
struct Four {
  f4 nx, ny, nz, nw, sx, sy, sz, tx, ty, tz;
};
struct Done {
  f4 nx, ny, nz, nw, tx, ty, tz, side;
};

TT_INLINE void LoadNormals(Four& k, const uint8_t* rec) {
  k.nx = ldraw(Sum(rec + 32)), k.ny = ldraw(Sum(rec + kRecord + 32)), k.nz = ldraw(Sum(rec + 2 * kRecord + 32)), k.nw = ldraw(Sum(rec + 3 * kRecord + 32));
  flipped(k.nx, k.ny, k.nz, k.nw);
}
TT_INLINE void LoadTangents(Four& k, const uint8_t* rec) {
  f4 a = ldraw(rec + 32), b = ldraw(rec + kRecord + 32), c = ldraw(rec + 2 * kRecord + 32), d = ldraw(rec + 3 * kRecord + 32);
  flipped(a, b, c, d);
  const f4 e = pair(rec + 48, rec + 2 * kRecord + 48), f = pair(rec + kRecord + 48, rec + 3 * kRecord + 48);
  k.sy = a, k.ty = b, k.sx = c, k.tx = d, k.sz = trn1(e, f), k.tz = trn2(e, f);
}

TT_INLINE void Store(uint8_t* vertex, uint32_t stride, Done& d) {
  uint8_t *v1 = vertex + stride, *v2 = v1 + stride, *v3 = v2 + stride;
  flipped(d.nx, d.ny, d.nz, d.nw), flipped(d.tx, d.ty, d.tz, d.side);
  st(vertex + 16, d.nx), st(vertex + 32, d.tx);
  st(v1 + 16, d.ny), st(v1 + 32, d.ty);
  st(v2 + 16, d.nz), st(v2 + 32, d.tz);
  st(v3 + 16, d.nw), st(v3 + 32, d.side);
}

// 1 / length by the game's steps: the estimate (0 where it is infinite), one Newton step.
TT_INLINE f4 InverseLength(f4 length2, f4 one, f4 half) {
  const f4 e = rsqrt(length2), x = sel(eq(e, splat(__builtin_inff())), zero(), e);
  return madd(nmsub(length2, mul(x, x), one), mul(half, x), x);
}

// Any four, to the letter.
[[gnu::noinline, gnu::cold]] inline void Any(uint8_t* vertex, uint32_t stride, uint32_t count, const uint8_t* rec, float limit) {
  const f4 one = splat(1.0f), half = splat(0.5f), none = zero();
  alignas(64) uint8_t four[4 * kRecord], out[4 * 64];
  for (uint32_t v = 0; v < 4; ++v) std::memcpy(four + v * kRecord, rec + (v < count ? v : 0) * kRecord, kRecord);
  Four k;
  Done d;
  LoadNormals(k, four), LoadTangents(k, four);
  const f4 nn = dot3(k.nx, k.ny, k.nz, k.nx, k.ny, k.nz);
  const f4 xn = InverseLength(nn, one, half);
  const f4 nx = mul(k.nx, xn), ny = mul(k.ny, xn), nz = mul(k.nz, xn);
  d.nx = nx, d.ny = ny, d.nz = nz;
  d.nw = mul(k.nw, InverseLength(nn, none, none));  // the step's constants are zeros in this lane
  // No tangent at all: an axis.
  const f4 flat = band(band(eq(none, k.sx), eq(none, k.sy)), eq(none, k.sz));
  const f4 up = ge(dot3(nx, ny, nz, none, one, none), splat(limit));
  const f4 sx = sel(flat, sel(up, one, none), k.sx), sy = sel(flat, sel(up, none, one), k.sy), sz = sel(flat, none, k.sz);
  const f4 back = sub(none, dot3(sx, sy, sz, nx, ny, nz));
  const f4 tx = add(mul(nx, back), sx), ty = add(mul(ny, back), sy), tz = add(mul(nz, back), sz);
  const f4 xt = InverseLength(dot3(tx, ty, tz, tx, ty, tz), one, half);
  const f4 ux = mul(tx, xt), uy = mul(ty, xt), uz = mul(tz, xt);
  d.tx = ux, d.ty = uy, d.tz = uz;
  // The binormal, turned to the side of the sum and normalized, against T x N.
  f4 bx = nmsub(sy, nz, mul(sz, ny)), by = nmsub(sz, nx, mul(sx, nz)), bz = nmsub(sx, ny, mul(sy, nx));
  const f4 sign = sel(negative(dot3(k.tx, k.ty, k.tz, bx, by, bz)), one, sub(none, one));
  bx = mul(bx, sign), by = mul(by, sign), bz = mul(bz, sign);
  const f4 xb = InverseLength(dot3(bx, by, bz, bx, by, bz), one, half);
  bx = mul(bx, xb), by = mul(by, xb), bz = mul(bz, xb);
  const f4 cx = nmsub(ny, uz, mul(nz, uy)), cy = nmsub(nz, ux, mul(nx, uz)), cz = nmsub(nx, uy, mul(ny, ux));
  d.side = sel(negative(dot3(bx, by, bz, cx, cy, cz)), one, sub(none, one));
  Store(out, 64, d);
  for (uint32_t v = 0; v < count; ++v) std::memcpy(vertex + size_t(v) * stride + 16, out + 64 * v + 16, 32);
}

// f(0), f(1), ...: several fours whose operations alternate. One four alone would wait for its own square roots most of the
// time: the chain through them is longer than what the core looks ahead.
template <int... I, class Fn>
TT_INLINE void Each(std::integer_sequence<int, I...>, Fn&& f) { (f(I), ...); }
#define TT_EACH(n) Each(std::make_integer_sequence<int, n>(), [&](int i) __attribute__((always_inline)) {

struct Normal {
  f4 x, y, z, length2;  // the last: the sum's, squared
};

// Sixteen vertices' normals: into the vertex buffer, and as components into n.
TT_INLINE void Normals(uint8_t* vertex, size_t stride, const uint8_t* rec, Normal* n, f4 one, f4 half) {
  Four k[4];
  f4 length2[4], x[4], y[4];
  TT_EACH(4) LoadNormals(k[i], rec + i * 4 * kRecord); });
  TT_EACH(4) length2[i] = dot3(k[i].nx, k[i].ny, k[i].nz, k[i].nx, k[i].ny, k[i].nz); });
  TT_EACH(4) x[i] = rsqrt(length2[i]); });
  TT_EACH(4) y[i] = madd(fnms(length2[i], mul(x[i], x[i]), one), mul(half, x[i]), x[i]); });
  TT_EACH(4)
    f4 a = mul(k[i].nx, y[i]), b = mul(k[i].ny, y[i]), c = mul(k[i].nz, y[i]), d = mul(k[i].nw, x[i]);  // the step's constants are zeros in w
    n[i].x = a, n[i].y = b, n[i].z = c, n[i].length2 = length2[i];
    flipped(a, b, c, d);
    uint8_t* v = vertex + size_t(i) * 4 * stride + 16;
    st(v, a), st(v + stride, b), st(v + 2 * stride, c), st(v + 3 * stride, d);
  });
}

// Eight vertices' tangents. False: one of them is not usual (see the file's head), nothing was stored.
TT_INLINE bool Tangents(uint8_t* vertex, size_t stride, const uint8_t* rec, const Normal* n, f4 one, f4 half) {
  Four k[2];
  f4 length2[2], x[2], good[2], side[2], tx[2], ty[2], tz[2];
  TT_EACH(2) LoadTangents(k[i], rec + i * 4 * kRecord); });
  TT_EACH(2)
    const Four& f = k[i];
    const f4 along = dot3(f.sx, f.sy, f.sz, n[i].x, n[i].y, n[i].z), back = sub(zero(), along);
    tx[i] = add(mul(n[i].x, back), f.sx), ty[i] = add(mul(n[i].y, back), f.sy), tz[i] = add(mul(n[i].z, back), f.sz);
    length2[i] = dot3(tx[i], ty[i], tz[i], tx[i], ty[i], tz[i]);
    good[i] = usual(n[i].length2, length2[i], along);
  });
  TT_EACH(2) x[i] = rsqrt(length2[i]); });
  TT_EACH(2)
    const Four& f = k[i];
    const f4 bx = fnms(f.sy, n[i].z, mul(f.sz, n[i].y)), by = fnms(f.sz, n[i].x, mul(f.sx, n[i].z)), bz = fnms(f.sx, n[i].y, mul(f.sy, n[i].x));
    side[i] = sel(negative(dot3(f.tx, f.ty, f.tz, bx, by, bz)), one, splat(-1.0f));
  });
  if (!all(band(good[0], good[1]))) [[unlikely]] return false;
  TT_EACH(2) x[i] = madd(fnms(length2[i], mul(x[i], x[i]), one), mul(half, x[i]), x[i]); });
  TT_EACH(2)
    f4 a = mul(tx[i], x[i]), b = mul(ty[i], x[i]), c = mul(tz[i], x[i]), d = side[i];
    flipped(a, b, c, d);
    uint8_t* v = vertex + size_t(i) * 4 * stride + 32;
    st(v, a), st(v + stride, b), st(v + 2 * stride, c), st(v + 3 * stride, d);
  });
  return true;
}
#undef TT_EACH

TT_INLINE void Vertices(uint8_t* vertex, uint32_t stride, uint32_t count, const uint8_t* rec, float limit) {
  const f4 one = splat(1.0f), half = splat(0.5f);
  for (; count >= 16; count -= 16, rec += 16 * kRecord, vertex += 16 * size_t(stride)) {
    Normal n[4];
    Normals(vertex, stride, rec, n, one, half);
    for (uint32_t k = 0; k < 16; k += 8) {
      uint8_t* v = vertex + size_t(k) * stride;
      const uint8_t* r = rec + size_t(k) * kRecord;
      if (Tangents(v, stride, r, n + k / 4, one, half)) [[likely]] continue;
      Any(v, stride, 4, r, limit), Any(v + 4 * size_t(stride), stride, 4, r + 4 * kRecord, limit);
    }
  }
  for (; count; count -= count < 4 ? count : 4, rec += 4 * kRecord, vertex += 4 * size_t(stride))
    Any(vertex, stride, count < 4 ? count : 4, rec, limit);
}

// The image's constants this file has as numbers.
inline bool Constants(uint8_t* base) {
  const auto is = [&](uint32_t ea, uint32_t x, uint32_t y, uint32_t z, uint32_t w) {
    const uint8_t* p = at(base, ea);
    return ((ld32(p) ^ x) | (ld32(p + 4) ^ y) | (ld32(p + 8) ^ z) | (ld32(p + 12) ^ w)) == 0;
  };
  constexpr uint32_t one = 0x3F800000u, half = 0x3F000000u, inf = 0x7F800000u, ones = 0xFFFFFFFFu;
  return is(0x825DB920u, one, one, one, 0) && is(0x825DB930u, half, half, half, 0) && is(0x825DB960u, one, 0, 0, 0) &&
         is(0x825DB970u, 0, one, 0, 0) && is(0x82616B30u, 0, 0, 0, 0) && is(0x82629FB0u, 0, 0, 0, one) &&
         is(0x82629FC0u, ones, ones, ones, 0) && is(0x82629FD0u, inf, inf, inf, inf);
}

}  // namespace mesh_820ECA18

inline bool n_820ECA18(PPCContext& ctx, uint8_t* base) {
  using namespace mesh_820ECA18;
  const uint8_t* mesh = at(base, ctx.r3.u32);
  const uint32_t turn = mesh[37] ? ld32(at(base, 0x82616728u)) : 0u;
  const uint32_t buffers = ld32(mesh), indices = ld32(at(base, buffers + 4 * (turn + 4)));
  const uint8_t* vb = at(base, ld32(at(base, buffers + 4 * turn)));
  uint8_t* ib = at(base, indices);

  const uint32_t n = ld32(vb), stride = ld32(vb + 212), data = ld32(vb + 28), welds = ld32(vb + 20);
  const uint8_t* format = at(base, ld32(vb + 8));
  const uint32_t has = ld32(format), types = ld16(format + 4);
  if (n == 0 || n > kMost || !vb[219] || ((data | stride) & 15u) || stride < 64) return false;
  if ((has & 0x404048u) != 0x4048u || ((types >> 9) & 7u) == 5u || ld32(vb + 104) != 16) return false;
  if (!vb[62] || vb[35] != 16 || vb[46] != 32 || vb[38] != 48) return false;
  if ((!ib[20] && !ld32(ib + 12)) || !Constants(base)) return false;
  uint16_t rep[kMost + 8];
  if (!Places(base, welds ? at(base, welds) : nullptr, n, rep)) return false;

  const uint64_t r3 = ctx.r3.u64;
  if (!ib[20]) {
    const uint32_t r1 = ctx.r1.u32;
    ctx.r1.u32 = r1 - 448u - 80u * n;  // where the game has it: the fence's address, on the stack, goes to the renderer
    ctx.r3.u64 = indices;
    sub_82158FD0(ctx, base);
    ctx.r1.u32 = r1;
  }
  const int32_t count = int32_t(ld32(ib));
  const uint8_t* index = at(base, ld32(ib + 16));
  const uint32_t triangles = count > 3 ? uint32_t(count - 1) / 3u : 0u;
  if (highest(index, 3 * triangles) >= n) {  // the index buffer's lock stays: the copy finds it done and goes on
    ctx.r3.u64 = r3;
    return false;
  }

  ctx.fpscr.enableFlushMode();
  uint8_t* const rec = at(base, (ctx.r1.u32 - 368u - 80u * n) & ~63u);
  uint8_t* const sums = rec + size_t(n) * kRecord;
  uint8_t* const vertex = at(base, data);
  std::memset(sums, 0, 16 * size_t(n));
  const f4 flip = ld(at(base, 0x825DA990u)), first = ld(vertex);
  const bool tag = std::isnan(get<3>(first));
  const f4 other = tag ? Gather<true>(vertex, stride, n, rec, sums, rep, flip, first) : Gather<false>(vertex, stride, n, rec, sums, rep, flip, first);
  Triangles(index, triangles, rec + 32);
  if (std::bit_cast<uint32_t>(get<3>(other)) != 0) [[unlikely]] Fourth(index, triangles, rec + 32, sums, n);
  Vertices(vertex, stride, n, rec, ldf(at(base, 0x82079F4Cu)) * 0.5f);
  card(base, data + 16, stride * (n - 1) + 32);
  return true;
}

}  // namespace tt::native

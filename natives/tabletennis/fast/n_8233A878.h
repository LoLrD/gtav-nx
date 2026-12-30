// sub_8233A878 - cloth particles against a body's collision mesh (one pass of the cloth solver).
//
//   r3 = cloth:  +8 first particle, +28 positions, +32 count (halfword), +36 previous positions, +44 -> list of halfwords: the
//                triangle each particle stands over (0xFFFF: none); friction +80 (stuck), +96 (sliding), +112 (the squared slip
//                up to which it sticks); the body's motion: matrix number [+328][+336] of the matrices at +320, plus +352
//   r4 = mesh:   +116 vertices (16 bytes), +124 triangles (32 bytes: unit normal, w; three vertex numbers, pad; the three
//                neighbours across the edges AB, BC, CA, pad: halfwords)
//   r5 = depth the cloth may sink in, r6 = thickness (a vector each), r7 = 1: with friction against the moving body
//
// Every particle remembers its triangle T and walks to a neighbour when it has left it, at most eight triangles a call:
//     dist = N . (P - A),  Q = P - A - N dist                      (its foot in T's plane, from A)
//     beyond AB = N . (Q x AB),  beyond CA = N . (AC x Q),  beyond BC = N . ((Q - AB) x BC)          (> 0: outside that edge)
//   inside T:   dist > thickness: nothing.  dist < -0.05: gone through; T = T's first neighbour.  Else contact with T.
//   outside T:  U = the neighbour across the edge it is farthest beyond; no such neighbour: nothing.
//     dist > thickness:   over U's plane too: nothing.  Inside U: T = U, contact with U.  Else T = U and on, unless the way on from
//                         U is T again (the game reads that from T's own neighbours, by U's edge number; kept).
//     dist <= thickness:  over U's plane, or outside U: T = U and on.  Inside U: contact with U (gone through: as above).
//   contact with normal N (dist stays the one over the first triangle):
//     P += N max(thickness - r5 - dist, 0);   with friction: V = the particle's step less the body's at that place,
//     S = V - N (N . V);  P -= (N . V < 0) * (|S|2 < +112 ? S * +80 : S * +96 / |S|)
//
// Particles do not read each other, so the order is free. Measured over 100,000 particles: 57 % stand outside T and over both
// planes, 18 % inside T and over it (nothing happens to these), 23 % touch T, 1.6 % touch U, 0.8 % walk on. Hence stages, each
// with four particles at a time and one vector a component:
//   stand, settle   for all, in blocks of 256: T's plane and edges, then the plane of U. The masks settle 98 %; a lane that
//                   touches T is noted for the contacts (no branch: the list grows by the mask's bit), the others are strays.
//   touch           the block's contacts, packed four together whatever triangles they lie on.
//   walk            the strays of all blocks together, against the edges of U; who walks on is a stray of the next round.
//                   Their contacts come last.
//
// Only comparisons read the edge numbers, so there the sign of a zero is free (`less`); the contact keeps every rounding step
// and every zero. w: without friction the game computes it like the rest. With friction it becomes the friction vector's own
// fourth word, a NaN, made quiet and negated, whatever the particle had there (a number in the second session); a cloth where
// that word is a number, and one whose arrays are not aligned (lvx would round down), never seen, are left to the copy.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// four calls 167,102 cycles against 41,638 (25 %), four of another session 180,606 against 43,492 (24 %).
#pragma once

namespace tt::native {

namespace cloth_8233A878 {

constexpr uint32_t kNone = 0xFFFFu;    // no triangle
constexpr uint32_t kBlock = 256;       // particles at a time: they are still in the first-level cache when their contacts are done
constexpr uint32_t kStrays = 512;      // collected over blocks: they are few
constexpr uint32_t kRounds = 8;

struct V3 {
  f4 x, y, z;
};
TT_INLINE V3 operator-(const V3& a, const V3& b) { return {sub(a.x, b.x), sub(a.y, b.y), sub(a.z, b.z)}; }
TT_INLINE f4 dot(const V3& a, const V3& b) { return dot3(a.x, a.y, a.z, b.x, b.y, b.z); }
TT_INLINE V3 splat3(const uint8_t* p) { return {splat(ldf(p)), splat(ldf(p + 4)), splat(ldf(p + 8))}; }

TT_INLINE f4 word(uint32_t v) { return simde_mm_castsi128_ps(simde_mm_set1_epi32(int32_t(v))); }
TT_INLINE uint64_t ld64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}
// Halfword k of four, the first in the highest bits.
template <int K>
TT_INLINE uint64_t half(uint64_t v) { return (v >> (48 - 16 * K)) & 0xFFFFu; }

#if defined(__aarch64__)
// c - a * b, one rounding: vnmsubfp but for the sign of a zero.
TT_INLINE f4 less(f4 a, f4 b, f4 c) {
  return simde__m128_from_neon_f32(vfmsq_f32(simde__m128_to_neon_f32(c), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b)));
}
TT_INLINE f4 minus(f4 a) { return simde__m128_from_neon_f32(vnegq_f32(simde__m128_to_neon_f32(a))); }
TT_INLINE f4 positive(f4 a) { return simde__m128_from_neon_f32(vreinterpretq_f32_u32(vcgtzq_f32(simde__m128_to_neon_f32(a)))); }
// The low half of each word: lane k in bits 16 k.
TT_INLINE uint64_t halves(f4 v) { return vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(v)))), 0); }
// Two masks, a byte a lane: a in the low four, b in the high four.
TT_INLINE uint64_t masks(f4 a, f4 b) {
  uint16x8_t h = vcombine_u16(vmovn_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(a))), vdup_n_u16(0));
  asm("xtn2 %0.8h, %1.4s" : "+w"(h) : "w"(simde__m128_to_neon_f32(b)));  // (the intrinsic becomes a UZP1: three operations)
  return vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(h)), 0);
}
// The 2d transposes by name: GCC writes the intrinsic as ZIP1 / ZIP2, the same shuffle but three operations on this core.
TT_INLINE f4 lows(f4 a, f4 b) {
  float32x4_t r;
  asm("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(simde__m128_to_neon_f32(a)), "w"(simde__m128_to_neon_f32(b)));
  return simde__m128_from_neon_f32(r);
}
TT_INLINE f4 highs(f4 a, f4 b) {
  float32x4_t r;
  asm("trn2 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(simde__m128_to_neon_f32(a)), "w"(simde__m128_to_neon_f32(b)));
  return simde__m128_from_neon_f32(r);
}
TT_INLINE f4 evens(f4 a, f4 b) { return simde__m128_from_neon_f32(vtrn1q_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
TT_INLINE f4 odds(f4 a, f4 b) { return simde__m128_from_neon_f32(vtrn2q_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b))); }
// Record number i of 16 (loaded) and of 32 bytes (its address), each with the shift in the instruction: GCC, told that this costs
// extra here, makes an operation more of it. The asm does not tell the compiler that it reads memory. That is safe here: the mesh and
// the previous positions are never written, a position is read only before its own particle is stored (and that store needs the
// value read), and n_8233A878 begins and ends with a barrier.
TT_INLINE f4 record16(const uint8_t* p, uint64_t i) {
  float32x4_t r;
  asm("ldr %q0, [%1, %2, lsl #4]" : "=w"(r) : "r"(p), "r"(i));
  return simde__m128_from_neon_f32(r);
}
TT_INLINE const uint8_t* record32(const uint8_t* p, uint64_t i) {
  const uint8_t* r;
  asm("add %0, %1, %2, lsl #5" : "=r"(r) : "r"(p), "r"(i));
  return r;
}
TT_INLINE bool any_bit(i4 v) { return vmaxvq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(simde_mm_castsi128_ps(v)))) != 0; }
#else
TT_INLINE bool any_bit(i4 v) { return simde_mm_movemask_epi8(simde_mm_cmpeq_epi8(v, simde_mm_setzero_si128())) != 0xFFFF; }
TT_INLINE f4 less(f4 a, f4 b, f4 c) { return sub(c, mul(a, b)); }
TT_INLINE f4 minus(f4 a) { return sub(zero(), a); }
TT_INLINE f4 positive(f4 a) { return gt(a, zero()); }
TT_INLINE uint64_t halves(f4 v) {
  const i4 i = simde_mm_castps_si128(v);
  return uint64_t(simde_mm_cvtsi128_si64(simde_mm_packs_epi32(i, i)));
}
TT_INLINE uint64_t masks(f4 a, f4 b) {
  const i4 h = simde_mm_packs_epi32(simde_mm_castps_si128(a), simde_mm_castps_si128(b));
  return uint64_t(simde_mm_cvtsi128_si64(simde_mm_packs_epi16(h, h)));
}
TT_INLINE f4 lows(f4 a, f4 b) { return simde_mm_movelh_ps(a, b); }
TT_INLINE f4 highs(f4 a, f4 b) { return simde_mm_movehl_ps(b, a); }
TT_INLINE f4 evens(f4 a, f4 b) { return simde_mm_shuffle_ps(simde_mm_shuffle_ps(a, b, 0x88), simde_mm_shuffle_ps(a, b, 0x88), 0xD8); }
TT_INLINE f4 odds(f4 a, f4 b) { return simde_mm_shuffle_ps(simde_mm_shuffle_ps(a, b, 0xDD), simde_mm_shuffle_ps(a, b, 0xDD), 0xD8); }
TT_INLINE f4 record16(const uint8_t* p, uint64_t i) { return ldraw(p + i * 16); }
TT_INLINE const uint8_t* record32(const uint8_t* p, uint64_t i) { return p + i * 32; }
#endif
// Four vectors of xyzw to one a component, and back.
TT_INLINE void turn(f4& a, f4& b, f4& c, f4& d) {
  const f4 p = evens(a, b), q = odds(a, b), r = evens(c, d), s = odds(c, d);
  a = lows(p, r), b = lows(q, s), c = highs(p, r), d = highs(q, s);
}

// x, y and z of four vectors in memory; the bytes are turned after the transpose, three times instead of four.
TT_INLINE V3 xyz(f4 a, f4 b, f4 c, f4 d) {
  turn(a, b, c, d);
  return {swap(a), swap(b), swap(c)};
}
TT_INLINE V3 gather(const uint8_t* a, const uint8_t* b, const uint8_t* c, const uint8_t* d) { return xyz(ldraw(a), ldraw(b), ldraw(c), ldraw(d)); }
TT_INLINE V3 gather(const uint8_t* p, uint64_t a, uint64_t b, uint64_t c, uint64_t d) {
  return xyz(record16(p, a), record16(p, b), record16(p, c), record16(p, d));
}

struct Cloth {
  uint8_t *positions, *list;
  const uint8_t *previous, *triangles, *vertices;
  f4 thickness;  // the greatest of its three: over it is over all
  f4 floor;      // -0.05
  V3 gap;        // thickness - r5
  f4 gap_w;
  // the friction
  V3 stuck, slide, stick, move;
  V3 row[4];
  f4 w;
};

// A particle outside `from`, farthest beyond the edge to `to`, and not over both planes.
struct Stray {
  uint32_t particle, from, to;
  bool above;  // over the plane of `from`, at `dist`
  float dist;
};
// What the stages hand to each other.
struct Notes {
  alignas(16) float dist[kStrays + 4];
  uint32_t touch[kStrays + 4], slot[kStrays + 4];  // contacts: the particle (from the block's first), its place in dist
  Stray stray[kStrays + 4];
  uint32_t touches, strays;
  uint32_t block;      // the block's first particle
  bool moved, listed;  // a position, a triangle was changed
};

struct Edges {
  f4 ab, bc, ca;
};
// N . (Q x E) with the original's rounding steps.
TT_INLINE f4 beyond(const V3& n, const V3& e, const V3& q) {
  return dot(n, {less(e.y, q.z, mul(e.z, q.y)), less(e.z, q.x, mul(e.x, q.z)), less(e.x, q.y, mul(e.y, q.x))});
}
TT_INLINE Edges edges(const V3& n, const V3& d, f4 dist, const V3& a, const V3& b, const V3& c) {
  const V3 q{less(n.x, dist, d.x), less(n.y, dist, d.y), less(n.z, dist, d.z)};
  const V3 ab = b - a, ac = c - a;
  return {beyond(n, ab, q), beyond(n, c - b, q - ab), minus(beyond(n, ac, q))};
}
TT_INLINE f4 outside(const Edges& e) { return bor(bor(positive(e.ab), positive(e.bc)), positive(e.ca)); }
// The edge it is farthest beyond, as the shift that brings its neighbour out of the four halfwords.
TT_INLINE uint64_t farthest(const Edges& e) {
  const f4 first = gt(e.ab, e.bc);
  const f4 way = bor(word(32), band(first, word(16)));  // AB: 48, BC: 32
  return halves(sel(gt(sel(first, e.ab, e.bc), e.ca), way, word(16)));
}
template <int K>
TT_INLINE uint32_t neighbour(uint64_t links, uint64_t shifts) { return uint32_t(links >> ((shifts >> (16 * K)) & 63)) & 0xFFFFu; }

TT_INLINE const uint8_t* triangle(const Cloth& c, uint64_t t) { return record32(c.triangles, t); }

// Four particles, each over a triangle: where they stand to it.
struct Standing {
  V3 p;
  f4 dist, above, out;
  uint64_t way;
  const uint8_t *T0, *T1, *T2, *T3;
};
TT_INLINE Standing stand(const Cloth& c, const V3& p, const uint8_t* T0, const uint8_t* T1, const uint8_t* T2, const uint8_t* T3) {
  const uint64_t v0 = ld64(T0 + 16), v1 = ld64(T1 + 16), v2 = ld64(T2 + 16), v3 = ld64(T3 + 16);
  const V3 n = gather(T0, T1, T2, T3);
  const V3 a = gather(c.vertices, half<0>(v0), half<0>(v1), half<0>(v2), half<0>(v3));
  const V3 b = gather(c.vertices, half<1>(v0), half<1>(v1), half<1>(v2), half<1>(v3));
  const V3 g = gather(c.vertices, half<2>(v0), half<2>(v1), half<2>(v2), half<2>(v3));
  const V3 d = p - a;
  const f4 dist = dot(n, d);
  const Edges e = edges(n, d, dist, a, b, g);
  return {p, dist, gt(dist, c.thickness), outside(e), farthest(e), T0, T1, T2, T3};
}
// The plane of U, the neighbour across the farthest edge, for those outside. Masks, a byte a lane: who touches T, and (from bit 32)
// who is not settled. A lane without a neighbour looks at its own triangle again: over it, it is settled rightly; under it,
// `leave` drops it.
TT_INLINE uint64_t settle(const Cloth& c, const Standing& s) {
  const uint32_t u0 = neighbour<0>(ld64(s.T0 + 24), s.way), u1 = neighbour<1>(ld64(s.T1 + 24), s.way);
  const uint32_t u2 = neighbour<2>(ld64(s.T2 + 24), s.way), u3 = neighbour<3>(ld64(s.T3 + 24), s.way);
  const uint8_t *const U0 = u0 == kNone ? s.T0 : triangle(c, u0), *const U1 = u1 == kNone ? s.T1 : triangle(c, u1);
  const uint8_t *const U2 = u2 == kNone ? s.T2 : triangle(c, u2), *const U3 = u3 == kNone ? s.T3 : triangle(c, u3);
  const V3 n = gather(U0, U1, U2, U3);
  const V3 a = gather(c.vertices, ld16(U0 + 16), ld16(U1 + 16), ld16(U2 + 16), ld16(U3 + 16));
  const f4 over = gt(dot(n, s.p - a), c.thickness);
  const f4 touch = bandn(ge(s.dist, c.floor), bor(s.above, s.out)), idle = bandn(s.above, bandn(s.out, over));
  return masks(touch, bor(touch, idle)) ^ 0xFFFFFFFF00000000ull;
}

// The lanes that are not settled, particles name[k] or, without names, row + k: on the list of strays; the few that fell through
// their triangle are done here. Their distances are noted already.
[[gnu::noinline, gnu::cold]] inline void leave(const Cloth& c, Notes& o, const uint32_t* names, uint32_t row, uint32_t rest, uint64_t way, f4 above, f4 out) {
  const uint64_t m = masks(above, out);
  for (uint32_t k = 0; k < 4; ++k, rest >>= 8) {
    if (!(rest & 1)) continue;
    const uint32_t at_ = names ? names[k] : row + k, i = o.block + at_;
    const uint32_t from = ld16(c.list + size_t(i) * 2);
    const uint8_t* const T = triangle(c, from);
    if (!((m >> (32 + 8 * k)) & 1)) {
      st16(c.list + size_t(i) * 2, ld16(T + 24));
      o.listed = true;
      continue;
    }
    const uint32_t to = uint32_t(ld64(T + 24) >> ((way >> (16 * k)) & 63)) & 0xFFFFu;
    if (to != kNone) o.stray[o.strays++] = {i, from, to, bool((m >> (8 * k)) & 1), o.dist[at_]};
  }
}

// Particles of the block by name, each over some triangle. The three words behind the names are ours.
[[gnu::noinline, gnu::cold]] inline void some(const Cloth& c, Notes& o, uint32_t* names, uint32_t n) {
  for (uint32_t k = n; k < ((n + 3) & ~3u); ++k) names[k] = names[n - 1];
  const uint8_t* const P = c.positions + size_t(o.block) * 16;
  const uint8_t* const list = c.list + size_t(o.block) * 2;
  for (uint32_t k = 0; k < n; k += 4) {
    const uint32_t* const s = names + k;
    const auto T = [&](uint32_t j) { return triangle(c, ld16(list + 2 * s[j])); };
    const Standing a = stand(c, gather(P, s[0], s[1], s[2], s[3]), T(0), T(1), T(2), T(3));
    const uint64_t m = settle(c, a);
    const uint32_t live = n - k < 4 ? 0xFFFFFFFFu >> (8 * (4 - (n - k))) : 0xFFFFFFFFu, rest = uint32_t(m >> 32) & live;
    alignas(16) float dist[4];
    simde_mm_store_ps(dist, a.dist);
    for (uint32_t j = 0; j < 4; ++j) {
      o.dist[s[j]] = dist[j];
      if (((uint32_t(m) & live) >> (8 * j)) & 1) o.touch[o.touches++] = s[j];
    }
    if (rest != 0) leave(c, o, s, 0, rest, a.way, a.above, a.out);
  }
}

// Is a particle over the plane of one more triangle?
[[gnu::noinline, gnu::cold]] inline bool over_plane(const Cloth& c, uint32_t particle, const uint8_t* T) {
  const uint64_t a = ld16(T + 16), i = particle;
  const f4 dist = dot(gather(T, T, T, T), gather(c.positions, i, i, i, i) - gather(c.vertices, a, a, a, a));
  return all(gt(dist, c.thickness));
}

// The strays walk: U's own edges and plane decide, and are what the next step starts from. Leaves their contacts in the lists.
[[gnu::noinline]] inline void walk(const Cloth& c, Notes& o) {
  uint32_t n = o.strays;
  o.strays = o.touches = 0, o.listed = true;
  for (uint32_t round = 1; n != 0; ++round) {
    for (uint32_t k = n; k < ((n + 3) & ~3u); ++k) o.stray[k] = o.stray[n - 1];
    uint32_t left = 0;
    for (uint32_t k = 0; k < n; k += 4) {
      const Stray x[4] = {o.stray[k], o.stray[k + 1], o.stray[k + 2], o.stray[k + 3]};  // (the list is refilled from its start)
      const Standing s = stand(c, gather(c.positions, x[0].particle, x[1].particle, x[2].particle, x[3].particle), triangle(c, x[0].to),
                               triangle(c, x[1].to), triangle(c, x[2].to), triangle(c, x[3].to));
      const uint64_t m = masks(s.above, s.out);
      alignas(16) float dist[4];
      simde_mm_store_ps(dist, s.dist);
      for (uint32_t j = 0; j < 4 && k + j < n; ++j) {
        const bool over = (m >> (8 * j)) & 1, beyond_u = (m >> (32 + 8 * j)) & 1;
        const uint32_t shift = uint32_t(s.way >> (16 * j)) & 63;
        const uint64_t links = ld64(triangle(c, x[j].from) + 24);
        uint8_t* const mine = c.list + size_t(x[j].particle) * 2;
        if (!beyond_u && (x[j].above || !over)) {
          if (x[j].above || x[j].dist >= get<0>(c.floor)) {
            st16(mine, x[j].to);
            o.touch[o.touches] = x[j].particle, o.slot[o.touches] = o.touches, o.dist[o.touches] = x[j].dist, ++o.touches;
          } else {
            st16(mine, uint32_t(half<0>(links)));
          }
          continue;
        }
        if (x[j].above && (uint32_t(links >> shift) & 0xFFFFu) == x[j].from) continue;
        st16(mine, x[j].to);
        if (round == kRounds || !beyond_u) continue;
        const uint32_t to = uint32_t(ld64(triangle(c, x[j].to) + 24) >> shift) & 0xFFFFu;
        if (to == kNone || (over && over_plane(c, x[j].particle, triangle(c, to)))) continue;
        o.stray[left++] = {x[j].particle, x[j].to, to, over, dist[j]};
      }
    }
    n = left;
  }
}

// The noted contacts, four at a time: particles at[k] from `first` on, their distances dist[slot[k]]; a particle's triangle is by
// now the one it touches.
struct Touching {
  const uint8_t *T0, *T1, *T2, *T3;
  uint32_t i0, i1, i2, i3;
  f4 dist;
};
TT_INLINE Touching touching(const Cloth& c, const uint8_t* list, const uint32_t* at_, const uint32_t* slot, const float* dist) {
  const uint32_t i0 = at_[0], i1 = at_[1], i2 = at_[2], i3 = at_[3];
  const auto T = [&](uint32_t i) { return triangle(c, ld16(list + size_t(i) * 2)); };
  return {T(i0), T(i1), T(i2), T(i3), i0, i1, i2, i3, make(dist[slot[0]], dist[slot[1]], dist[slot[2]], dist[slot[3]])};
}
// normal * depth + position
TT_INLINE f4 lift(f4 normal, f4 gap, f4 dist, f4 position) { return madd(normal, max(sub(gap, dist), zero()), position); }
TT_INLINE void put(uint8_t* P, uint32_t i0, uint32_t i1, uint32_t i2, uint32_t i3, f4 x, f4 y, f4 z, f4 w) {
  turn(x, y, z, w);
  straw(P + size_t(i0) * 16, x), straw(P + size_t(i1) * 16, y), straw(P + size_t(i2) * 16, z), straw(P + size_t(i3) * 16, w);
}

[[gnu::noinline]] inline void touch_only(const Cloth& c, uint32_t first, const uint32_t* at_, const uint32_t* slot, const float* dist, uint32_t n) {
  uint8_t* const P = c.positions + size_t(first) * 16;
  for (uint32_t k = 0; k < n; k += 4) {
    const Touching t = touching(c, c.list + size_t(first) * 2, at_ + k, slot + k, dist);
    f4 nx = ldraw(t.T0), ny = ldraw(t.T1), nz = ldraw(t.T2), nw = ldraw(t.T3);
    f4 px = record16(P, t.i0), py = record16(P, t.i1), pz = record16(P, t.i2), pw = record16(P, t.i3);
    turn(nx, ny, nz, nw), turn(px, py, pz, pw);
    put(P, t.i0, t.i1, t.i2, t.i3, swap(lift(swap(nx), c.gap.x, t.dist, swap(px))), swap(lift(swap(ny), c.gap.y, t.dist, swap(py))),
        swap(lift(swap(nz), c.gap.z, t.dist, swap(pz))), swap(lift(swap(nw), c.gap_w, t.dist, swap(pw))));
  }
}

// 1 / |S| as the game has it: a root estimate and a step, times S.S, a reciprocal estimate and a step; for N groups side by side.
template <int N>
TT_INLINE void invert(const f4* slip2, f4* inverse) {
  const f4 one = splat(1.0f), half_ = splat(0.5f), infinite = word(0x7F800000u);
  f4 r[N];
#pragma GCC unroll 8
  for (int j = 0; j < N; ++j) r[j] = rsqrt(slip2[j]);
#pragma GCC unroll 8
  for (int j = 0; j < N; ++j) r[j] = bandn(r[j], eq(r[j], infinite));
#pragma GCC unroll 8
  for (int j = 0; j < N; ++j) r[j] = mul(slip2[j], madd(nmsub(slip2[j], mul(r[j], r[j]), one), mul(half_, r[j]), r[j]));
#pragma GCC unroll 8
  for (int j = 0; j < N; ++j) {
    const f4 i = rcp(r[j]);
    inverse[j] = madd(i, nmsub(i, r[j], one), i);
  }
}

// With friction the way from the slip to 1 / |S| is one chain of 200 cycles with little to do beside it: in a loop of its own it
// runs for up to 32 contacts at once.
[[gnu::noinline]] inline void touch_rub(const Cloth& c, uint32_t first, const uint32_t* at_, const uint32_t* slot, const float* dist, uint32_t n) {
  constexpr uint32_t kGroups = 8;
  struct Rub {
    V3 p, s;
    f4 on;
  } rub[kGroups];
  f4 slip2[kGroups], inverse[kGroups];
  for (f4& v : slip2) v = zero();
  uint8_t* const P = c.positions + size_t(first) * 16;
  const uint8_t* const Q = c.previous + size_t(first) * 16;
  const uint8_t* const list = c.list + size_t(first) * 2;
  const f4 one = splat(1.0f), w = swap(c.w);
  for (uint32_t done = 0; done < n; done += 4 * kGroups) {
    const uint32_t groups = n - done < 4 * kGroups ? (n - done + 3) >> 2 : kGroups;
    // Out of the body, and the slip along it.
    for (uint32_t g = 0; g < groups; ++g) {
      const Touching t = touching(c, list, at_ + done + 4 * g, slot + done + 4 * g, dist);
      const V3 normal = gather(t.T0, t.T1, t.T2, t.T3), p0 = gather(P, t.i0, t.i1, t.i2, t.i3), q = gather(Q, t.i0, t.i1, t.i2, t.i3);
      const V3 p{lift(normal.x, c.gap.x, t.dist, p0.x), lift(normal.y, c.gap.y, t.dist, p0.y), lift(normal.z, c.gap.z, t.dist, p0.z)};
      const auto turned = [&](f4 a, f4 b, f4 g_, f4 h) { return add(add(mul(p.x, a), mul(p.y, b)), add(mul(p.z, g_), h)); };
      const V3 body{turned(c.row[0].x, c.row[1].x, c.row[2].x, c.row[3].x), turned(c.row[0].y, c.row[1].y, c.row[2].y, c.row[3].y),
                    turned(c.row[0].z, c.row[1].z, c.row[2].z, c.row[3].z)};
      const V3 v = (p - q) - ((p - body) - c.move);
      const f4 vn = dot(v, normal);
      const V3 s = v - V3{mul(normal.x, vn), mul(normal.y, vn), mul(normal.z, vn)};
      rub[g] = {p, s, band(gt(zero(), vn), one)};
      slip2[g] = dot(s, s);
    }
    groups > 4 ? invert<8>(slip2, inverse) : invert<4>(slip2, inverse);
    for (uint32_t g = 0; g < groups; ++g) {
      const V3 &p = rub[g].p, &s = rub[g].s;
      const f4 on = rub[g].on, l2 = slip2[g], i = inverse[g];
      const f4 x = nmsub(sel(gt(c.stick.x, l2), mul(c.stuck.x, s.x), mul(mul(c.slide.x, s.x), i)), on, p.x);
      const f4 y = nmsub(sel(gt(c.stick.y, l2), mul(c.stuck.y, s.y), mul(mul(c.slide.y, s.y), i)), on, p.y);
      const f4 z = nmsub(sel(gt(c.stick.z, l2), mul(c.stuck.z, s.z), mul(mul(c.slide.z, s.z), i)), on, p.z);
      const uint32_t* const m = at_ + done + 4 * g;
      put(P, m[0], m[1], m[2], m[3], swap(x), swap(y), swap(z), w);
    }
  }
}

TT_INLINE void contacts(const Cloth& c, Notes& o, uint32_t first, const uint32_t* slot, bool friction) {
  const uint32_t n = o.touches;
  if (n == 0) return;
  // The last four are made up with the last one: it is computed, and stored, the same way more than once.
  uint32_t* const slots = o.slot;
  for (uint32_t k = n; k < ((n + 3) & ~3u); ++k) o.touch[k] = o.touch[n - 1], slots[k] = slots[n - 1];
  o.moved = true;
  friction ? touch_rub(c, first, o.touch, slot, o.dist, n) : touch_only(c, first, o.touch, slot, o.dist, n);
}

}  // namespace cloth_8233A878

inline bool n_8233A878(PPCContext& ctx, uint8_t* base) {
  using namespace cloth_8233A878;
  const uint8_t* const cloth = at(base, ctx.r3.u32);
  const uint8_t* const mesh = at(base, ctx.r4.u32);
  const int32_t first = int32_t(ld32(cloth + 8)), end = int32_t(ld16(cloth + 32));
  if (first >= end) return true;
  const uint32_t positions = ld32(cloth + 28), previous = ld32(cloth + 36), list = ld32(at(base, ld32(cloth + 44)));
  const uint32_t triangles = ld32(mesh + 124), vertices = ld32(mesh + 116);
  const bool friction = (ctx.r7.u32 & 0xFFFFu) == 1;
  const uint32_t w = ld32(cloth + 92);
  if (first < 0 || ((positions | previous | triangles | vertices | ctx.r3.u32 | ctx.r5.u32 | ctx.r6.u32) & 15) != 0) return false;
  if (friction && (w & 0x7FFFFFFFu) <= 0x7F800000u) return false;
  ctx.fpscr.enableFlushMode();
  asm volatile("" ::: "memory");

  Cloth c;
  c.positions = at(base, positions), c.previous = at(base, previous), c.list = at(base, list);
  c.triangles = at(base, triangles), c.vertices = at(base, vertices);
  const uint8_t *const thick = at(base, ctx.r6.u32), *const sink = at(base, ctx.r5.u32);
  const f4 thickness = ld(thick), gap = sub(thickness, ld(sink));
  const float t0 = get<0>(thickness), t1 = get<1>(thickness), t2 = get<2>(thickness);
  const float most = t0 > t1 ? t0 : t1;
  c.thickness = t0 == t0 && t1 == t1 && t2 == t2 ? splat(most > t2 ? most : t2) : word(0x7FC00000u);  // over a NaN is nothing
  c.floor = splat(ldf(at(base, 0x8202C490u)));
  c.gap = {lane<0>(gap), lane<1>(gap), lane<2>(gap)}, c.gap_w = lane<3>(gap);
  if (friction) {
    const uint8_t* const matrix = at(base, ld32(cloth + 320) + (ld32(at(base, ld32(cloth + 328) + (ld32(cloth + 336) << 2))) << 6));
    c.stuck = splat3(cloth + 80), c.slide = splat3(cloth + 96), c.stick = splat3(cloth + 112), c.move = splat3(cloth + 352);
    for (int k = 0; k < 4; ++k) c.row[k] = splat3(matrix + 16 * k);
    c.w = word((w | 0x00400000u) ^ 0x80000000u);
  }

  Notes o;
  o.strays = 0, o.moved = o.listed = false;
  const auto walkers = [&] {
    walk(c, o);
    contacts(c, o, 0, o.slot, friction);
  };
  for (uint32_t block = uint32_t(first); block < uint32_t(end); block += kBlock) {
    const uint32_t n = uint32_t(end) - block < kBlock ? uint32_t(end) - block : kBlock;
    const uint8_t* const pos = c.positions + size_t(block) * 16;
    const uint8_t* const tri = c.list + size_t(block) * 2;
    o.touches = 0, o.block = block;

    // Who stands over no triangle is left out: a block with such a one goes by name, as does a tail of less than four.
    uint32_t k = 0, named = 0;
    i4 most0 = simde_mm_setzero_si128(), most1 = most0;
    for (; k + 16 <= n; k += 16) {
      most0 = simde_mm_max_epu16(most0, simde_mm_loadu_si128(tri + 2 * k));
      most1 = simde_mm_max_epu16(most1, simde_mm_loadu_si128(tri + 2 * k + 16));
    }
    bool holes = any_bit(simde_mm_cmpeq_epi16(simde_mm_max_epu16(most0, most1), simde_mm_set1_epi16(-1)));
    for (; k < n; ++k) holes |= ld16(tri + 2 * k) == kNone;
    k = 0;
    if (n >= 4 && !holes) [[likely]] {
      // The two halves of a group wait long for their results: the first half of the next group is computed in between.
      const auto begin = [&](uint32_t at_) __attribute__((always_inline)) {
        const uint8_t* const P = pos + 16 * at_;
        const uint64_t t = ld64(tri + 2 * at_);
        const Standing s = stand(c, gather(P, P + 16, P + 32, P + 48), triangle(c, half<0>(t)), triangle(c, half<1>(t)), triangle(c, half<2>(t)),
                                 triangle(c, half<3>(t)));
        simde_mm_store_ps(o.dist + at_, s.dist);
        return s;
      };
      uint32_t* top = o.touch;  // the list grows by the mask's bit: no branch
      const auto finish = [&](const Standing& s, uint32_t at_) __attribute__((always_inline)) {
        const uint64_t m = settle(c, s);
        *top = at_, top += m & 1;
        *top = at_ + 1, top += (m >> 8) & 1;
        *top = at_ + 2, top += (m >> 16) & 1;
        *top = at_ + 3, top += (m >> 24) & 1;
        if ((m >> 32) != 0) [[unlikely]] leave(c, o, nullptr, at_, uint32_t(m >> 32), s.way, s.above, s.out);
      };
      Standing s = begin(0);
      for (k = 4; k + 4 <= n; k += 4) {
        const Standing next = begin(k);
        finish(s, k - 4);
        s = next;
      }
      finish(s, k - 4);
      o.touches = uint32_t(top - o.touch);
    }
    for (; k < n; ++k)
      if (ld16(tri + 2 * k) != kNone) o.slot[named++] = k;
    if (named != 0) some(c, o, o.slot, named);
    contacts(c, o, block, o.touch, friction);
    if (o.strays > kStrays - kBlock) walkers();
  }
  if (o.strays != 0) walkers();
  const uint32_t all = uint32_t(end - first);
  if (o.moved) card(base, positions + uint32_t(first) * 16, all * 16);
  if (o.listed) card(base, list + uint32_t(first) * 2, all * 2);
  asm volatile("" ::: "memory");
  return true;
}

}  // namespace tt::native

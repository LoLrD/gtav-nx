// The box around what a camera sees of a box: sub_82148778's work, for n_82148778.h and n_82149CE8.h.
//
// The game takes the eight corners into camera space (the inverse of an affine matrix), builds six planes (two sines, two
// cosines), cuts each of the six faces by each plane (Sutherland-Hodgman) and takes every vertex left back to the world,
// into a running minimum and maximum: 36 cuts and 142 vertex tests a box.
//
// Here the corners' camera places come first, four at a time, and one test asks whether all of them are inside all planes. If so
// every cut is known to change nothing: the corners go back to the world once each, not three times. Everything else goes to
// Cut, which does what the game does, but only for the faces and planes that meet: from the sides of the corners it knows which
// cuts change nothing and which leave nothing.
//
// Exactness. The inside test takes 1 / 2^20 more than the cosine, which covers the two ways the game rounds a corner's distance (it
// adds in another order for the vertex before than for the vertex itself). The game keeps the LAST of equal values
// as minimum or maximum; that can only be seen where all are zeros of both signs, so a side whose ends are both 0 goes to
// Cut too, which keeps the game's order.
#pragma once
#include <algorithm>
#include <cmath>

#include "cpu/hot/natives/turn_a57.h"

namespace tt::native {

namespace seen_box {

using namespace turn_a57;

REX_EXTERN(sub_824343A8);  // sin
REX_EXTERN(sub_82434480);  // cos

// ---- shuffles --------------------------------------------------------------------------------------------------------------------
#if defined(__aarch64__)
TT_INLINE f4 SwapPairs(f4 v) { return F(vrev64q_f32(N(v))); }  // v1 v0 v3 v2
TT_INLINE f4 LargerBits(f4 a, f4 b) { return F(vreinterpretq_f32_u32(vmaxq_u32(vreinterpretq_u32_f32(N(a)), vreinterpretq_u32_f32(N(b))))); }
TT_INLINE f4 BitsBelow(f4 a, f4 b) { return F(vreinterpretq_f32_u32(vcltq_u32(vreinterpretq_u32_f32(N(a)), vreinterpretq_u32_f32(N(b))))); }
TT_INLINE float LargestBits(f4 v) { return std::bit_cast<float>(vmaxvq_u32(vreinterpretq_u32_f32(N(v)))); }
TT_INLINE f4 Abs(f4 v) { return F(vabsq_f32(N(v))); }
// The least (greatest) of a's lanes, of b's, of c's, of c's.
TT_INLINE f4 Least(f4 a, f4 b, f4 c) { return F(vpminq_f32(vpminq_f32(N(a), N(b)), vpminq_f32(N(c), N(c)))); }
TT_INLINE f4 Greatest(f4 a, f4 b, f4 c) { return F(vpmaxq_f32(vpmaxq_f32(N(a), N(b)), vpmaxq_f32(N(c), N(c)))); }
TT_INLINE f4 LastFrom(f4 v, f4 w) { return F(vcopyq_laneq_f32(N(v), 3, N(w), 3)); }  // v0 v1 v2 w3
#else
TT_INLINE f4 SwapPairs(f4 v) { return simde_mm_shuffle_ps(v, v, 0xB1); }
TT_INLINE f4 LargerBits(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_max_epu32(simde_mm_castps_si128(a), simde_mm_castps_si128(b))); }
TT_INLINE f4 BitsBelow(f4 a, f4 b) {
  const i4 x = simde_mm_castps_si128(a), y = simde_mm_castps_si128(b);
  return simde_mm_castsi128_ps(simde_mm_xor_si128(simde_mm_cmpeq_epi32(simde_mm_max_epu32(x, y), x), simde_mm_set1_epi32(-1)));
}
TT_INLINE float LargestBits(f4 v) {
  const f4 a = LargerBits(v, SwapPairs(v));
  return get<0>(LargerBits(a, lane<2>(a)));
}
TT_INLINE f4 Abs(f4 v) { return simde_mm_andnot_ps(simde_mm_set1_ps(-0.0f), v); }
TT_INLINE f4 Least(f4 a, f4 b, f4 c) {
  f4 d = c;
  transpose(a, b, c, d);
  return min(min(a, b), min(c, d));
}
TT_INLINE f4 Greatest(f4 a, f4 b, f4 c) {
  f4 d = c;
  transpose(a, b, c, d);
  return max(max(a, b), max(c, d));
}
TT_INLINE f4 LastFrom(f4 v, f4 w) { return sel(simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0, -1)), w, v); }
#endif
TT_INLINE f4 Bits(uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return simde_mm_castsi128_ps(simde_mm_setr_epi32(int(a), int(b), int(c), int(d))); }

// ---- the angles ----------------------------------------------------------------------------------------------------------------------
struct Angle {
  float sin, cos;
};
// The C library's sine and cosine (sub_824343A8, sub_82434480) for an angle in kSmall..kLarge: both take the same odd polynomial
// of the distance to a multiple of pi, which is 0 for the sine there and pi / 2 (less the angle) for the cosine.
constexpr double kSmall = 0x1p-20, kLarge = 1.5;
TT_INLINE double Odd(double r) {
  const double y = r * r;
  double p = std::fma(0x1.880ff6993df95p-49, y, -0x1.ae420dc08499cp-41);
  p = std::fma(p, y, 0x1.6123c686ad43p-33);
  p = std::fma(p, y, -0x1.ae6454b5dc0abp-26);
  p = std::fma(p, y, 0x1.71de3a524f063p-19);
  p = std::fma(p, y, -0x1.a01a01a013e1ap-13);
  p = std::fma(p, y, 0x1.11111111110bp-7);
  p = std::fma(p, y, -0x1.5555555555555p-3);
  return std::fma(p, y, 1.0) * r;
}
TT_INLINE Angle Small(double a) {
  // pi / 2 in two parts, as there
  return {float(Odd(a)), float(-Odd((a - 0x1.921fb544p+0) - 0x1.0b4611a6p-34))};
}
[[gnu::noinline, gnu::cold]] inline Angle Library(PPCContext& ctx, uint8_t* base, double a) {
  Angle r;
  ctx.f1.f64 = a;
  sub_824343A8(ctx, base);
  r.sin = float(ctx.f1.f64);
  ctx.f1.f64 = a;
  sub_82434480(ctx, base);
  r.cos = float(ctx.f1.f64);
  return r;
}

// ---- the scene -----------------------------------------------------------------------------------------------------------------------
struct Scene {
  f4 cx, cy, cz;       // the camera matrix by columns: X.x Y.x Z.x T.x, ...
  f4 x[2], y[2], z[2];  // the corners in camera space. Lane: bit 0 = the larger x, bit 1 = the smaller z; second set: the larger y
  float first_z, last_z;  // the camera's near and far
  Angle h, v;  // half the angle of view, across and up
};
// (Apart from the Scene, which goes to Cut in memory: this can stay in registers.)
struct Back {
  f4 i0, i1, i2, i3;  // the camera's inverse, by rows
  float det;
  bool usual;  // the angles are of a size Small() can do
};
struct Bounds {
  f4 least, greatest;
};

// Columns of the inverse's rows, times the determinant and without the signs of the odd places: a lane is a * b - c * d with the
// first product exact, as in the game's scalar code. (k1 = 1 0 0, k2 = 2 2 1 of a column.)
struct Pick {
  f4 k1, k2;
};
TT_INLINE Pick Picks(f4 c) {
  const f4 s = SwapPairs(c);
  return {Low(s, c), Low(lane<2>(c), s)};
}
TT_INLINE f4 Minor(const Pick& a, const Pick& b) { return Fused(a.k1, b.k2, bxor(mul(b.k1, a.k2), splat(-0.0f))); }

// The largest of the nine |m|, for the game's test of a singular matrix. Rarely asked.
[[gnu::noinline, gnu::cold]] inline bool Singular(const Scene& s, float det) {
  const f4 xyz = Bits(~0u, ~0u, ~0u, 0);
  const f4 m = band(LargerBits(LargerBits(Abs(s.cx), Abs(s.cy)), Abs(s.cz)), xyz);
  return !(std::fabs(det) > LargestBits(m) * 0x1.828c0cp-22f);
}

// A camera-space vector's place in the world (the game's order: (x + y) + (z + T)), one column for four corners.
TT_INLINE f4 World(f4 x, f4 y, f4 z, f4 column) {
  return add(add(mulk<0>(x, column), mulk<1>(y, column)), add(mulk<2>(z, column), lane<3>(column)));
}

// ---- the slow way: the box meets a plane ---------------------------------------------------------------------------------------------
struct Plane {
  float x, y, z, d;
};
struct Polygon {
  f4 v[256];  // four vertices, at most two for one a plane
};
// The game's two sums for a vertex's distance: as the vertex at hand and as the one before.
TT_INLINE float Now(const Plane& p, float x, float y, float z) { return std::fmaf(p.x, x, std::fmaf(p.y, y, p.z * z)) + p.d; }
TT_INLINE float Before(const Plane& p, float x, float y, float z) { return std::fmaf(p.z, z, std::fmaf(p.x, x, p.y * y)) + p.d; }

// One polygon by one plane, the inside being distance <= 0.
inline int CutOne(const Plane& p, const f4* in, int n, f4* out) {
  f4 before = in[n - 1];
  int count = 0;
  for (int i = 0; i < n; ++i) {
    const f4 now = in[i];
    const float d = Now(p, get<0>(now), get<1>(now), get<2>(now)), e = Before(p, get<0>(before), get<1>(before), get<2>(before));
    const bool in_now = d <= 0.0f, in_before = e <= 0.0f;
    if (in_now != in_before) out[count++] = add(before, mul(sub(now, before), splat(e / (e - d))));
    if (in_now) out[count++] = now;
    before = now;
  }
  return count;
}

// The camera's six planes in its own space; the four at the sides `margin` further out.
TT_INLINE void Planes(const Scene& s, float margin, Plane (&p)[6]) {
  p[0] = {0.0f, 0.0f, 1.0f, s.first_z}, p[1] = {0.0f, 0.0f, -1.0f, -s.last_z};
  p[2] = {-s.h.cos, 0.0f, s.h.sin, -margin}, p[3] = {s.h.cos, 0.0f, s.h.sin, -margin};
  p[4] = {0.0f, -s.v.cos, s.v.sin, -margin}, p[5] = {0.0f, s.v.cos, s.v.sin, -margin};
}

// The planes a sphere leaves out, a bit each: n . centre - d > 0.
[[gnu::noinline, gnu::cold]] inline uint32_t LeftOut(const Plane* plane, f4 centre) {
  uint32_t skip = 0;
  for (int p = 0; p < 6; ++p) {
    const float dot = (plane[p].x * get<0>(centre) + plane[p].y * get<1>(centre)) + plane[p].z * get<2>(centre);
    if (dot - plane[p].d > 0.0f) skip |= 1u << p;
  }
  return skip;
}

// False if nothing is left.
[[gnu::noinline]] inline bool Cut(const Scene& s, uint32_t skip, Bounds& b) {
  Plane plane[6];
  Planes(s, 0.0f, plane);
  // The faces: corners by number (bit 0 the larger x, bit 1 the larger y, bit 2 the smaller z), in the game's order (0x825E4CB0).
  static constexpr uint8_t kFace[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {2, 3, 7, 6}, {0, 1, 5, 4}, {0, 2, 6, 4}, {1, 3, 7, 5}};

  float x[8], y[8], z[8];
  f4 view[8], world[8];
  for (int g = 0; g < 2; ++g) {
    f4 a = s.x[g], c = s.y[g], d = s.z[g], e = zero();
    f4 wa = World(a, c, d, s.cx), wb = World(a, c, d, s.cy), wc = World(a, c, d, s.cz), wd = zero();
    transpose(a, c, d, e), transpose(wa, wb, wc, wd);
    const int k = 2 * g;
    view[k] = a, view[k + 1] = c, view[k + 4] = d, view[k + 5] = e;
    world[k] = wa, world[k + 1] = wb, world[k + 4] = wc, world[k + 5] = wd;
  }
  for (int i = 0; i < 8; ++i) x[i] = get<0>(view[i]), y[i] = get<1>(view[i]), z[i] = get<2>(view[i]);
  uint32_t now[6] = {}, before[6] = {};  // a bit a corner: inside, by either sum
  for (int p = 0; p < 6; ++p)
    for (int i = 0; i < 8; ++i) {
      now[p] |= uint32_t(Now(plane[p], x[i], y[i], z[i]) <= 0.0f) << i;
      before[p] |= uint32_t(Before(plane[p], x[i], y[i], z[i]) <= 0.0f) << i;
    }

  f4 least = splat(__FLT_MAX__), greatest = splat(-__FLT_MAX__);
  const auto take = [&](f4 w) __attribute__((always_inline)) {
    least = sel(gt(w, least), least, w);
    greatest = sel(gt(greatest, w), greatest, w);
  };
  bool any = false;
  if (skip == 63) return false;  // the game's count of vertices stays 0
  Polygon poly[2];
  for (const auto& face : kFace) {
    const uint32_t mine = (1u << face[0]) | (1u << face[1]) | (1u << face[2]) | (1u << face[3]);
    int n = 4, at = 0;
    bool whole = true;
    for (int p = 0; p < 6 && n != 0; ++p) {
      if ((skip >> p) & 1) continue;
      if (whole) {
        if ((now[p] & before[p] & mine) == mine) continue;
        if (((now[p] | before[p]) & mine) == 0) {
          n = 0;
          break;
        }
        whole = false;
        for (int i = 0; i < 4; ++i) poly[at].v[i] = view[face[i]];
      }
      n = CutOne(plane[p], poly[at].v, n, poly[1 - at].v);
      at = 1 - at;
    }
    if (n == 0) continue;
    any = true;
    if (whole) {
      for (int i = 0; i < 4; ++i) take(world[face[i]]);
      continue;
    }
    f4 rx = s.cx, ry = s.cy, rz = s.cz, rt = zero();
    transpose(rx, ry, rz, rt);
    for (int i = 0; i < n; ++i) {
      const f4 v = poly[at].v[i];
      take(add(add(mulk<0>(rx, v), mulk<1>(ry, v)), add(mulk<2>(rz, v), rt)));
    }
  }
  b = {least, greatest};
  return any;
}

// The camera (rows X, Y, Z, T at `camera`), its inverse and its angles. Leaves the vector unit's mode set: denormals are zeros.
TT_INLINE void Look(PPCContext& ctx, uint8_t* base, const uint8_t* camera, float first_z, float last_z, float fov, float aspect, Scene& s, Back& r) {
  ctx.fpscr.disableFlushMode();
  s.first_z = first_z <= 0.1f ? first_z : 0.1f, s.last_z = last_z;
  const float up = fov * 0x1.1df46ap-7f, across = up * aspect;  // half of it, in radians
  r.usual = up >= float(kSmall) && up <= float(kLarge) && across >= float(kSmall) && across <= float(kLarge);
  if (r.usual) [[likely]]
    s.h = Small(across), s.v = Small(up);
  else
    s.h = Library(ctx, base, across), s.v = Library(ctx, base, up);

  // The camera's inverse: rows i0, i1, i2 and the translation i3.
  const Columns c = Turn(ld(camera), ld(camera + 16), ld(camera + 32), ld(camera + 48));
  s.cx = c.x, s.cy = c.y, s.cz = c.z;
  const Pick px = Picks(c.x), py = Picks(c.y), pz = Picks(c.z);
  const f4 m0 = Minor(py, pz), m1 = Minor(px, pz), m2 = Minor(px, py);
  const float det = std::fmaf(get<0>(c.z), get<0>(m2), std::fmaf(get<0>(c.x), get<0>(m0), -(get<0>(c.y) * get<0>(m1))));
  const float most = LargestBits(LargerBits(LargerBits(Abs(c.x), Abs(c.y)), Abs(c.z)));  // of the translation too: never less
  const f4 middle = Bits(0, 0x80000000u, 0, 0), outer = Bits(0x80000000u, 0, 0x80000000u, 0);
  const f4 scale = splat(1.0f / det);
  r.i0 = bxor(mul(scale, m0), middle), r.i1 = bxor(mul(scale, m1), outer), r.i2 = bxor(mul(scale, m2), middle);
  r.i3 = bxor(Fused(lane<3>(c.z), r.i2, Fused(r.i1, lane<3>(c.y), mulk<3>(r.i0, c.x))), splat(-0.0f));
  r.det = det;
  if (!(std::fabs(det) > most * 0x1.828c0cp-22f)) [[unlikely]]
    if (Singular(s, det)) r.i0 = ld(camera), r.i1 = ld(camera + 16), r.i2 = ld(camera + 32), r.i3 = ld(camera + 48);  // used as it is
  ctx.fpscr.enableFlushMode();
}

// Which planes are left out, a mask each, for four corners at once.
struct Left {
  f4 p0, p1, p2, p3, p4, p5;
  uint32_t bits;
};
TT_INLINE Left LeftMasks(uint32_t skip) {
  const auto mask = [&](int p) __attribute__((always_inline)) { return simde_mm_castsi128_ps(simde_mm_set1_epi32(-int((skip >> p) & 1u))); };
  return {mask(0), mask(1), mask(2), mask(3), mask(4), mask(5), skip};
}

// The part of the box (centre, size) that the camera sees, and a box around it. False: nothing. (The fourth words are left alone.)
template <bool kSkips>
TT_INLINE bool See(Scene& s, const Back& r, f4 centre, f4 size, const Left& left, Bounds& b) {
  // The corners in camera space.
  const f4 half = mul(size, splat(0.5f));
  const f4 lo = sub(centre, half), hi = add(centre, half);
  const f4 ends = Evens(lo, hi);  // lo.x hi.x lo.z hi.z
  const f4 x = Low(ends, ends), z = Low(lane<3>(ends), lane<2>(ends));
  const f4 below = mulk<1>(r.i1, lo), above = mulk<1>(r.i1, hi);
  const f4 xx = mulk<0>(x, r.i0), xy = mulk<1>(x, r.i0), xz = mulk<2>(x, r.i0);
  const f4 zx = add(mulk<0>(z, r.i2), lane<0>(r.i3)), zy = add(mulk<1>(z, r.i2), lane<1>(r.i3)), zz = add(mulk<2>(z, r.i2), lane<2>(r.i3));
  s.x[0] = add(add(xx, lane<0>(below)), zx), s.y[0] = add(add(xy, lane<1>(below)), zy), s.z[0] = add(add(xz, lane<2>(below)), zz);

  // Inside all planes, for four corners: |x| cos < -z sin, the same up, and -far <= z <= -near.
  const f4 slopes = make(s.h.cos * 0x1.00001p+0f, s.h.sin, s.v.cos * 0x1.00001p+0f, s.v.sin);
  const f4 first = splat(-s.first_z), last = splat(-s.last_z), none = zero();
  const auto inside = [&](int g) __attribute__((always_inline)) {
    if constexpr (kSkips) {  // each side by itself; in front of the camera in any case (behind it `slopes` errs the wrong way)
      const f4 x = mulk<0>(s.x[g], slopes), y = mulk<2>(s.y[g], slopes), zh = mulk<1>(s.z[g], slopes), zv = mulk<3>(s.z[g], slopes);
      const f4 sides = band(bor(gt(x, zh), left.p2), bor(gt(none, add(zh, x)), left.p3));
      const f4 heights = band(bor(gt(y, zv), left.p4), bor(gt(none, add(zv, y)), left.p5));
      const f4 depths = band(bor(ge(first, s.z[g]), left.p0), bor(ge(s.z[g], last), left.p1));
      return band(band(sides, heights), band(depths, gt(none, s.z[g])));
    }
    const f4 across_ = maddk<1>(s.z[g], slopes, mulk<0>(Abs(s.x[g]), slopes));
    const f4 up_ = maddk<3>(s.z[g], slopes, mulk<2>(Abs(s.y[g]), slopes));
    return band(band(gt(none, across_), gt(none, up_)), band(ge(first, s.z[g]), ge(s.z[g], last)));
  };
  f4 good = inside(0);
  f4 wx = World(s.x[0], s.y[0], s.z[0], s.cx), wy = World(s.x[0], s.y[0], s.z[0], s.cy), wz = World(s.x[0], s.y[0], s.z[0], s.cz);
  f4 lx = wx, ly = wy, lz = wz;
  if (std::bit_cast<uint32_t>(get<1>(lo)) == std::bit_cast<uint32_t>(get<1>(hi))) {
    s.x[1] = s.x[0], s.y[1] = s.y[0], s.z[1] = s.z[0];
  } else {
    s.x[1] = add(add(xx, lane<0>(above)), zx), s.y[1] = add(add(xy, lane<1>(above)), zy), s.z[1] = add(add(xz, lane<2>(above)), zz);
    good = band(good, inside(1));
    const f4 vx = World(s.x[1], s.y[1], s.z[1], s.cx), vy = World(s.x[1], s.y[1], s.z[1], s.cy), vz = World(s.x[1], s.y[1], s.z[1], s.cz);
    lx = min(wx, vx), ly = min(wy, vy), lz = min(wz, vz);
    wx = max(wx, vx), wy = max(wy, vy), wz = max(wz, vz);
  }
  b = {Least(lx, ly, lz), Greatest(wx, wy, wz)};
  // A side from 0 to 0, or an end that is no finite number: |ends| - 1 as an integer is then no smaller than FLT_MAX.
  const f4 farther = LargerBits(Abs(b.least), Abs(b.greatest));
  const f4 plain = BitsBelow(simde_mm_castsi128_ps(simde_mm_add_epi32(simde_mm_castps_si128(farther), simde_mm_set1_epi32(-1))), splat(__FLT_MAX__));
  if (~Lanes(band(good, plain)) != 0 || !r.usual || left.bits == 63) [[unlikely]] return Cut(s, left.bits, b);
  return true;
}

}  // namespace seen_box

}  // namespace tt::native

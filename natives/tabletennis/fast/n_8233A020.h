// sub_8233A020 - cloth particles against a cone with round ends (a limb): those inside are pushed out to its surface and dragged
// along with it.
//
//   r3 = cloth, r4 = shape, r5 = candidate list, r6 = depth allowed, r7 = skin thickness, r8 = 1 with friction
//   (cloth_collision.h: the cloth's fields, the bounding sphere, the friction and how the work is laid out).
//   shape: +112 / +128 radius at the two ends, +144 length, +160 / +176 sine and cosine of the side's slope, +192 the first end
//   of the axis, +224 its direction.
//
// For a particle P, with s = axis . (P - end) and the planes where the side leaves the round ends,
// low = sine (r1 + skin) and high = sine (r2 + skin) + length:
//     s < low:   t = 0,       r = r1,  the slope 0
//     s < high:  t = s,       r = cosine (r1 + skin) - (s - low) sine
//     else:      t = length,  r = r2                                 and  Q = P - (end + axis * t)
//     touches if |Q|2 < r2;   normal = (Q + axis * sine |Q|) / its length,
//     P += normal * max(r - cosine |Q| - allowed, 0),   then the friction.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 81,594 and 69,994 cycles against 16,774 and 16,580 (21, 24 %); a short call 647 against 222.
#pragma once
#include "cpu/hot/natives/cloth_collision.h"

namespace tt::native {

namespace cloth_8233A020 {

using namespace cloth_collision;

struct Cone {
  f4 axis, length, r1, r2, sine, cosine, low, high, side, allowed, end_w;
  Point end;

  TT_INLINE Cone(const uint8_t* s, f4 skin, f4 allowed_, f4& sound) {
    r1 = ld(s + 112), r2 = ld(s + 128), length = ld(s + 144), sine = ld(s + 160), cosine = ld(s + 176), axis = ld(s + 224);
    const f4 e = ld(s + 192), r = add(r1, skin);
    end = Splat3(e), end_w = lane<3>(e), allowed = allowed_;
    sound = band(band(sound, band(even(r1), even(r2))), band(even(length), band(even(sine), even(cosine))));
    low = mul(sine, r), high = madd(sine, add(r2, skin), length), side = mul(cosine, r);
    const f4 sum = add(add(low, high), side);
    sound = band(sound, eq(sub(sum, sum), zero()));  // all finite: no radius is a NaN
  }
  // From the axis point that counts for the particle (t along the axis) to it, the radius there, and the mask of the first end.
  TT_INLINE Vec8 From(const Vec8& p, f8& t, f8& radius, f8& below) const {
    const f8 s = dot(p - end, axis), over = s - low, on_side = negative(s - high);
    below = negative(over);
    t = bandn(sel(on_side, s, length), below);
    radius = sel(below, r1, sel(on_side, side - over * sine, r2));
    return p - Along(end, axis, t);
  }
  TT_INLINE f8 Inside(const Vec8& p) const {
    f8 t, radius, below;
    const Vec8 q = From(p, t, radius, below);
    return wider(radius * radius, dot(q, q));
  }

  TT_INLINE void Reach(Contact& c, const Vec8& p) const {
    const Vec8 n = From(p, c.extra[1], c.depth, c.extra[0]);
    Put(c.n, n);
    c.square = dot(n, n);
  }
  TT_INLINE void Push(Contact* contacts, uint32_t groups, const Constants& k) const {
    Contact* c = contacts;
    for (uint32_t i = 0; i < groups; ++i, ++c) {
      const f8 below = c->extra[0], length_ = c->length;
      const Vec8 n = Along(c->n, axis, bandn(sine, below) * length_);
      c->depth = max((c->depth - length_ * sel(below, k.one, cosine)) - allowed, zero());
      Put(c->n, n);
      c->square = dot(n, n);
    }
    c = contacts;
    for (uint32_t i = 0; i < groups; ++i, ++c) {
      const f8 depth = c->depth;
      const Vec8 n = c->n * rsqrt(c->square), p = c->p;
      Put(c->n, n);
      Put(c->p, {madd(n.x, depth, p.x), madd(n.y, depth, p.y), madd(n.z, depth, p.z)});
    }
  }
  // The fourth lane of the same steps, where the root's 1 and 1/2 are 0: the length without its last step.
  TT_INLINE f8 PushW(const Contact& c, f8 w, const Constants& k) const {
    const f8 below = c.extra[0], length_ = c.square * RootEstimate(c.square, k), slope = bandn(sine, below);
    const f8 depth = max((c.depth - length_ * sel(below, k.one, cosine)) - allowed, zero());
    const f8 n = madd(lane<3>(axis), slope * length_, w - madd(lane<3>(axis), c.extra[1], end_w));
    const Vec8 v = Along(c.n, axis, slope * c.length);
    return madd(n * rsqrt(dot(v, v)), depth, w);
  }
};

}  // namespace cloth_8233A020

inline bool n_8233A020(PPCContext& ctx, uint8_t* base) { return cloth_collision::Run<cloth_8233A020::Cone>(ctx, base); }

}  // namespace tt::native

// sub_82339D68 - cloth particles against a capsule: those inside are pushed out to its surface and dragged along with it.
//
//   r3 = cloth, r4 = shape, r5 = candidate list, r6 = depth allowed, r7 = skin thickness, r8 = 1 with friction
//   (cloth_collision.h: the cloth's fields, the bounding sphere, the friction and how the work is laid out).
//   shape: +112 radius, +128 length, +144 one end of the axis, +176 its direction.
//
// For a particle P, with R = radius + skin:
//     t = clamp(axis . (P - end), 0, length),   Q = P - (end + axis * t)          (from the nearest point of the axis)
//     touches if |Q|2 < R2;   normal = Q / |Q|,   P += normal * max(R - |Q| - allowed, 0),   then the friction.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// with a cloth at the capsule 40,887 and 49,755 cycles against 10,951 and 11,887 (27, 24 %); short calls
// 904 against 296 and 48 against 7.
#pragma once
#include "cpu/hot/natives/cloth_collision.h"

namespace tt::native {

namespace cloth_82339D68 {

using namespace cloth_collision;

struct Capsule {
  f4 axis, length, radius, radius2, allowed, end_w;
  Point end;

  TT_INLINE Capsule(const uint8_t* s, f4 skin, f4 allowed_, f4& sound) {
    const f4 r = ld(s + 112), e = ld(s + 144);
    length = ld(s + 128), axis = ld(s + 176), end = Splat3(e), end_w = lane<3>(e), allowed = allowed_;
    sound = band(sound, band(even(r), even(length)));
    radius = add(r, skin);
    radius2 = mul(radius, radius);
  }
  // From the nearest point of the axis to the particle.
  TT_INLINE Vec8 From(const Vec8& p, f8& t) const {
    t = dot(p - end, axis);
    t = bandn(sel(gt(t, length), length, t), gt(zero(), t));
    return p - Along(end, axis, t);
  }
  TT_INLINE f8 Inside(const Vec8& p) const {
    f8 t;
    const Vec8 q = From(p, t);
    return wider(radius2, dot(q, q));
  }

  TT_INLINE void Reach(Contact& c, const Vec8& p) const {
    const Vec8 n = From(p, c.extra[0]);
    Put(c.n, n);
    c.square = dot(n, n);
  }
  TT_INLINE void Push(Contact* c, uint32_t groups, const Constants& k) const {
    for (uint32_t i = 0; i < groups; ++i, ++c) {
      const f8 depth = max((radius - c->length) - allowed, zero());
      const Vec8 n = c->n * Reciprocal(c->length, k), p = c->p;
      Put(c->n, n);
      Put(c->p, {madd(n.x, depth, p.x), madd(n.y, depth, p.y), madd(n.z, depth, p.z)});
    }
  }
  // The fourth lane of the same steps, where the refinements' 1 and 1/2 are 0: the length without its last step, and a
  // "reciprocal" that is next to nothing.
  TT_INLINE f8 PushW(const Contact& c, f8 w, const Constants& k) const {
    const f8 q = w - madd(lane<3>(axis), c.extra[0], end_w);
    const f8 depth = max((radius - c.square * RootEstimate(c.square, k)) - allowed, zero()), e = rcp(c.length);
    return madd(q * madd(e, nmsub(e, c.length, zero()), e), depth, w);
  }
};

}  // namespace cloth_82339D68

inline bool n_82339D68(PPCContext& ctx, uint8_t* base) { return cloth_collision::Run<cloth_82339D68::Capsule>(ctx, base); }

}  // namespace tt::native

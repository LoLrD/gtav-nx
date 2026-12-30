// sub_820FCE88 - a player's shirt, once a frame: the cloth's points put into the mesh, then the normals and tangents made anew
// (sub_820ECA18) and the buffers given back.
//
//   r3 = the shirt: +36 -> +28 the simulated points (xyzw each), +40 for each vertex the number of its point (-1: none),
//   +60 the model (+8 -> +12 its bones, a halfword), +64, +68, +72 where in it the mesh is, +124 the skeleton's pose.
//
// The points are in the world, the mesh is relative to the first bone. With M that bone's matrix (rows r0 r1 r2 t) and c the
// bone's place in the model at rest, a vertex is
//     t' = t - (r0 c.x + r1 c.y + r2 c.z)          the matrix that takes the bone's own place out first
//     d = point - t',   (d . r0, d . r1, d . r2, d . r1)          the fourth word is the second again, whatever it is for
//
// What the game does: it has the whole pose converted that way (sub_8214D270: 182 or 189 bones, onto the stack) and uses the
// first; then, for each vertex, loads that matrix again, makes three dot products, puts them together through the stack and
// calls sub_82156EC0, which looks at the format and the lock and calls memcpy for the 16 bytes.
//
// How it is done here:
//  - Only the first bone's matrix is made. The others lie on the dead part of the stack, nothing reads them.
//  - The matrix is turned over once, columns C0 = (r0.x, r1.x, r2.x, r1.x), C1, C2. A vertex is then (C0 d.x + C1 d.y) + C2 d.z:
//    the same products and the same sums as the three dot products, all four words at once, from the point's bytes to the
//    vertex's with nothing to put together. (Four vertices at a time, a component a vector, would take more: the fourth word comes
//    free here, and what eight transposing operations each way cost is more than the lanes save.)
//  - The numbers of the points are looked through first, sixteen at a time: with no -1 among them (never seen, but done) the
//    loop has no condition but its end.
//  - Format, lock, stride and address are looked at once.
//
// Left to the copy (never seen): a format without a position or one that is not 16 bytes, a skeleton without bones.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// without sub_820ECA18 and a memset that both call 82,562 cycles against 14,390 (17 %), in both sessions.
#pragma once

REX_EXTERN(sub_82157A78);  // locks a vertex buffer (r3): its +28, +219
REX_EXTERN(sub_82157B28);  // gives it back
REX_EXTERN(sub_82159058);  // gives an index buffer (r3) back
REX_EXTERN(sub_820ECA18);  // a mesh's (r3) normals and tangents

namespace tt::native {

namespace shirt_820FCE88 {

// a * v[2] + 0: the game's dot product adds its third term to a zero (the fourth), so it never is -0.
TT_INLINE f4 third(f4 a, f4 v) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vfmaq_laneq_f32(vdupq_n_f32(0.0f), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(v), 2));
#else
  return add(mulk<2>(a, v), zero());
#endif
}
// (a x + b y) + c z, v = (x, y, z, -)
TT_INLINE f4 along(f4 a, f4 b, f4 c, f4 v) { return add(add(mulk<0>(a, v), mulk<1>(b, v)), third(c, v)); }

// The largest of n big-endian words, unsigned: -1 if there is one.
TT_INLINE uint32_t largest(const uint8_t* p, uint32_t n) {
  uint32_t top = 0, i = 0;
#if defined(__aarch64__)
  const auto four = [&](uint32_t k) { return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + 4 * (i + k)))); };
  uint32x4_t m = vdupq_n_u32(0);
  for (; i + 16 <= n; i += 16) m = vmaxq_u32(m, vmaxq_u32(vmaxq_u32(four(0), four(4)), vmaxq_u32(four(8), four(12))));
  top = vmaxvq_u32(m);
#endif
  for (; i < n; ++i) top = ld32(p + 4 * i) > top ? ld32(p + 4 * i) : top;
  return top;
}

struct Place {
  f4 x, y, z, t;  // the columns, and t'
};

TT_INLINE f4 Vertex(const Place& m, const uint8_t* point) { return along(m.x, m.y, m.z, sub(ld(point), m.t)); }

// Every vertex has a point.
TT_INLINE void All(const Place& m, const uint8_t* points, const uint8_t* number, uint32_t n, uint8_t* out, uint32_t stride) {
  const auto one = [&](uint64_t k) {
    st(out, Vertex(m, points + 16 * k));
    out += stride;
  };
  for (; n >= 4; n -= 4, number += 16) {
    uint64_t a, b;
    std::memcpy(&a, number, 8), std::memcpy(&b, number + 8, 8);
    a = __builtin_bswap64(a), b = __builtin_bswap64(b);
    prefetch(out + 8 * size_t(stride)), prefetch(out + 9 * size_t(stride)), prefetch(out + 10 * size_t(stride)), prefetch(out + 11 * size_t(stride));
    one(a >> 32), one(uint32_t(a)), one(b >> 32), one(uint32_t(b));
  }
  for (; n; --n, number += 4) one(ld32(number));
}

}  // namespace shirt_820FCE88

inline bool n_820FCE88(PPCContext& ctx, uint8_t* base) {
  using namespace shirt_820FCE88;
  const auto word = [&](uint32_t ea) { return ld32(at(base, ea)); };
  const uint8_t* self = at(base, ctx.r3.u32);
  const uint32_t model = ld32(self + 60), pose = ld32(self + 124), bones = ld16(at(base, word(model + 8) + 12));
  const uint8_t* skeleton = at(base, pose);
  const uint32_t rest = ld32(skeleton + 4);

  const uint32_t part = word(word(model + 4 * (ld32(self + 64) + 16)));
  const uint32_t mesh = word(word(part + 4 * ld32(self + 68)) + 4) + 40 * ld32(self + 72);
  const auto turn = [&] { return *at(base, mesh + 37) ? word(0x82616728u) : 0u; };
  const uint32_t buffer = word(word(mesh) + 4 * turn());
  uint8_t* vb = at(base, buffer);
  const int32_t n = int32_t(ld32(vb));
  if (ld16(at(base, rest + 12)) == 0 || !(word(ld32(vb + 8)) & 1u) || ld32(vb + 92) != 16) return false;

  const uint32_t r1 = ctx.r1.u32, frame = r1 - 176u - 64u * bones;  // the game's, for what it calls
  if (n > 0) {
    const uint32_t points = word(ld32(self + 36) + 28), numbers = ld32(self + 40);
    const uint8_t* number = at(base, numbers);
    const uint32_t top = largest(number, uint32_t(n));
    if (top != ~0u && (top >> 28 || points + 16 * top < points)) return false;

    // The buffer is locked for the first vertex that is written.
    uint32_t first = 0;
    if (top == ~0u)
      while (first < uint32_t(n) && ld32(number + 4 * first) == ~0u) ++first;
    if (first < uint32_t(n)) {
      if (!vb[219]) {
        ctx.r1.u32 = frame - 112u, ctx.r3.u64 = buffer;
        sub_82157A78(ctx, base);
        ctx.r1.u32 = r1;
      }
      ctx.fpscr.enableFlushMode();
      const uint8_t* bone = at(base, word(ld32(skeleton + 24) + 8 * ld16(skeleton + 34)) & ~15u);
      const uint32_t pivots = ld32(skeleton + 36);
      const f4 c = ld(at(base, (pivots ? word(pivots + 4) : word(rest) + 80) & ~15u));
      const f4 r0 = ld(bone), r1x = ld(bone + 16), r2 = ld(bone + 32);
      f4 a = r0, b = r1x, e = r2, f = r1x;
      transpose(a, b, e, f);
      const Place m = {a, b, e, sub(ld(bone + 48), along(r0, r1x, r2, c))};

      const uint32_t stride = ld32(vb + 212), to = ld32(vb + 28) + vb[32];
      if (top != ~0u) {
        All(m, at(base, points & ~15u), number, uint32_t(n), at(base, to), stride);
        card(base, to, stride * uint32_t(n - 1) + 16);
      } else {
        for (uint32_t v = first; v < uint32_t(n); ++v)
          if (const uint32_t k = ld32(number + 4 * v); k != ~0u) {
            st(at(base, to + stride * v), Vertex(m, at(base, (points + 16 * k) & ~15u)));
            card(base, to + stride * v, 16);
          }
      }
    }
  }

  ctx.r1.u32 = frame;
  ctx.r3.u64 = mesh;
  sub_820ECA18(ctx, base);
  ctx.r3.u64 = buffer;
  sub_82157B28(ctx, base);
  ctx.r3.u64 = word(word(mesh) + 4 * (turn() + 4));
  sub_82159058(ctx, base);
  ctx.r1.u32 = r1;
  return true;
}

}  // namespace tt::native

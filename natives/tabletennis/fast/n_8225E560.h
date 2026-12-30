// sub_8225E560 - draws an object's models, those geometries whose material belongs in one bucket.
//
//   r3 = the object: +48 its lists of models, one for each level of detail (+0 -> the models, +4 how many, a halfword)
//   r4 = the group of materials (draw_state.h, "a model's geometries"), r5 -> the bones' matrices, 64 bytes each
//   r6 = the bucket, r7 = the level of detail, r8 -> -> a bit for each bone: whether what hangs on it is seen; 0: everything is
//   r9 = a byte: skinned models are drawn by sub_820F1E50, which gets r10 (never in the calls recorded)
//
//   for each model: the world matrix is set at the camera, if it is not the one set for the model before: a skinned model's vertices
//   come to their place by the bones (the identity, 0x825DB960), any other hangs on one bone; then the model's geometries of this
//   bucket are drawn or, if a list is being made, collected (n_820F1CD0.h; sub_820F1A98 for the others: only what the camera sees).
//
// The world matrix (sub_82153DC0). The camera (0x825FBE80 -> it) holds rows of vectors, a product is world * view with the row left:
//   +0 the matrix as it came, +128 the matrix, +192 it again (for normals), +256 = it x view (+448), +320 = that x projection (+576),
//   +384 the view's inverse, +640 = the +320 x viewport (+704); then the 20 rows from +128 on go to the device's shader constants, the
//   vertex shader's (+1920) and the pixel shader's (+6016), registers 0 to 19, with their "changed" bits (+16, +24).
//
// What is different here:
//   - Of a product, a row is a sum of the other matrix's rows by one row's four words: four multiplications by a lane and three
//     additions, no transposed matrix (the game turns the matrices and makes 48 dot products, one word each). Same sums, same order.
//   - The rows go from the registers to every place they belong: the game copies the matrix word by word, twice, and reads all 20 rows
//     back twice for the shaders.
//   - Whether the camera sees a sphere is asked in single precision, all six planes at once, with a bound for the rounding; only what is
//     closer than that goes through the game's sums in double (draw::Visible). A model with one geometry is asked for once.
//   - Drawing a geometry (sub_820EFC00) is written in (draw::DrawGeometry), and a skinned model's search (sub_820F1CD0).
//   The bucket could be asked before the spheres, which would save most of the tests of a model seen in part. The materials of hidden
//   geometries would then be read, which the game never does (and their pages are in no recording): left in the game's order.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// without what both call (sub_82159148, sub_8215A370, sub_8215B638, sub_820EE710, sub_8244A540) one model with one geometry
// 1,092 cycles against 609 (56 %), of another session 825 against 487 (59 %).
//
// It never declines and returns nothing.
#pragma once
#include "cpu/hot/natives/draw_state.h"

REX_EXTERN(sub_820F1E50);
REX_EXTERN(sub_82153DC0);
REX_EXTERN(sub_8225E458);

namespace tt::native {

namespace models_8225E560 {

using draw::mark_page;

// v with its fourth word from c.
TT_INLINE f4 with_w(f4 v, f4 c) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vcopyq_laneq_f32(simde__m128_to_neon_f32(v), 3, simde__m128_to_neon_f32(c), 0));
#else
  return simde_mm_shuffle_ps(v, simde_mm_shuffle_ps(v, c, 0x0A), 0x84);
#endif
}

struct Matrix {
  f4 r[4];
};
TT_INLINE Matrix Load(const uint8_t* p) { return {ld(p), ld(p + 16), ld(p + 32), ld(p + 48)}; }
TT_INLINE void Store(uint8_t* p, const Matrix& m) {  // as it lies in memory
  straw(p, m.r[0]), straw(p + 16, m.r[1]), straw(p + 32, m.r[2]), straw(p + 48, m.r[3]);
}
TT_INLINE Matrix Swap(const Matrix& m) { return {swap(m.r[0]), swap(m.r[1]), swap(m.r[2]), swap(m.r[3])}; }
TT_INLINE f4 Row(f4 a, const Matrix& b) {
  return add(add(mulk<0>(b.r[0], a), mulk<1>(b.r[1], a)), add(mulk<2>(b.r[2], a), mulk<3>(b.r[3], a)));
}
TT_INLINE Matrix Product(const Matrix& a, const Matrix& b) { return {Row(a.r[0], b), Row(a.r[1], b), Row(a.r[2], b), Row(a.r[3], b)}; }

// sub_82153DC0, sub_82153570, sub_82153380.
TT_INLINE void SetWorld(PPCContext& ctx, uint8_t* base, uint32_t matrix) {
  const uint32_t camera = ld32(at(base, draw::kCamera));
  if (((camera | matrix) & 15u) != 0 || matrix - camera + 64 < 64 + 768) [[unlikely]] {  // never so
    ctx.r3.u64 = camera, ctx.r4.u64 = matrix, ctx.r5.u64 = matrix;
    sub_82153DC0(ctx, base);
    return;
  }
  uint8_t* const c = at(base, camera);
  const uint8_t* const from = at(base, matrix);
  const Matrix came = {ldraw(from), ldraw(from + 16), ldraw(from + 32), ldraw(from + 48)};
  const f4 w = ldraw(at(base, 0x8202D0BCu)), zeros = lane<2>(w);  // 1, -, 0
  const Matrix world = {with_w(came.r[0], zeros), with_w(came.r[1], zeros), with_w(came.r[2], zeros), with_w(came.r[3], w)};
  Store(c, came), Store(c + 128, world), Store(c + 192, world);
  ctx.fpscr.enableFlushMode();
  const Matrix a = Product(Swap(world), Load(c + 448)), b = Product(a, Load(c + 576)), d = Product(b, Load(c + 704));
  const Matrix view = Swap(a), clip = Swap(b);
  Store(c + 256, view), Store(c + 320, clip), Store(c + 640, Swap(d));
  mark_page(base, camera), mark_page(base, camera + 703);

  const Matrix inverse = {ldraw(c + 384), ldraw(c + 400), ldraw(c + 416), ldraw(c + 432)};
  const uint32_t device = ld32(at(base, 0x825FBD68u));
  const auto constants = [&](uint32_t first, uint32_t changed) {
    uint8_t* const to = at(base, first);
    Store(to, world), Store(to + 64, world), Store(to + 128, view), Store(to + 192, clip), Store(to + 256, inverse);
    mark_page(base, first), mark_page(base, first + 319);
    *at(base, changed) |= 0xF8;  // registers 0-19, a bit for four
    mark_page(base, changed);
  };
  constants((device + 1920) & ~15u, device + 16);
  constants((device + 6016) & ~15u, device + 24);
}

}  // namespace models_8225E560

inline bool n_8225E560(PPCContext& ctx, uint8_t* base) {
  using namespace models_8225E560;
  constexpr uint32_t kIdentity = 0x825DB960u;
  const uint32_t r1 = ctx.r1.u32, object = ctx.r3.u32, group = ctx.r4.u32, matrices = ctx.r5.u32, bucket = ctx.r6.u32, lod = ctx.r7.u32;
  const uint32_t seen = ctx.r8.u32, other = ctx.r9.u32 & 0xFFu, extra = ctx.r10.u32;
  *at(base, r1 + 71) = uint8_t(other);  // its argument's place in the caller's frame
  ctx.r1.u64 = r1 - 240;

  const uint8_t* const list = at(base, ld32(at(base, object + 4 * (lod + 12))));
  const draw::Walk walk{at(base, group), draw::BucketBits(bucket), lod, matrices};
  int32_t set = -2;  // the bone whose matrix is set, -1 the identity
  uint32_t n = ld16(list + 4);
  for (uint32_t i = 0; i < n; ++i, n = ld16(list + 4)) {
    const uint8_t* const models = at(base, ld32(list) + 4 * i);
    const uint32_t model = ld32(models);
    if (i + 2 < n) prefetch(at(base, ld32(models + 8)));
    if (model == 0) continue;
    const uint8_t* const m = at(base, model);
    const uint32_t bone = m[19];
    if (seen != 0) [[unlikely]]
      if ((ld32(at(base, ld32(at(base, seen)) + 4 * (bone >> 5))) >> (bone & 31) & 1) == 0) continue;
    const bool skinned = m[21] != 0;
    const int32_t want = skinned || m[24] != 0 ? -1 : int32_t(bone);
    if (want != set) set = want, SetWorld(ctx, base, want < 0 ? kIdentity : matrices + 64 * bone);

    if (skinned) {
      const uint32_t bones = m[16];
      if (other != 0) [[unlikely]] {
        ctx.r3.u64 = model, ctx.r4.u64 = extra, ctx.r5.u64 = group, ctx.r6.u64 = matrices;
        ctx.r7.u64 = bones, ctx.r8.u64 = bucket, ctx.r9.u64 = lod;
        sub_820F1E50(ctx, base);
        continue;
      }
    } else if (*at(base, 0x8261671Du) != 0) [[unlikely]] {
      ctx.r3.u64 = matrices + 64 * bone, ctx.r4.u64 = 0x8261A100u, ctx.r5.u64 = 0x8261A140u;
      sub_8225E458(ctx, base);
    }
    const uint32_t count = ld16(m + 22);
    uint32_t spheres = 0;
    if (!skinned && (spheres = ld32(m + 8)) != 0) {
      const uint32_t part = draw::Visible(ctx, base, spheres);
      if (part == 0) continue;
      if (part == 2 || count == 1) spheres = 0;
    }
    uint32_t first = 0;
    if (spheres == 0) {
      first = draw::Find(base, walk.group, walk.bits, m, ld32(at(base, draw::kForced)), 0, count);
      if (first == count) continue;
    }
    if (skinned)
      draw::DrawFrom<true>(ctx, base, walk, model, m[16], first, 0);
    else
      draw::DrawFrom<false>(ctx, base, walk, model, 0, first, spheres);
  }
  ctx.r1.u64 = r1;
  return true;
}

}  // namespace tt::native

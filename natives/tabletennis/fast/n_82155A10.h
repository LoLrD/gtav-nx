// sub_82155A10 - skins a character's vertices on the CPU: four weighted bones a vertex; position, normal and tangent.
//
//   r3 = the mesh in its bind pose (a vertex buffer object), r9 = the buffer to fill (0: the mesh itself), r8 = vertices,
//   r4 = the bones' matrices (64 bytes, four rows xyzw, the last row the translation), r6 = halfwords: bone slot of the mesh ->
//   matrix. r5 and r7 are not read.
//
// A vertex, 96 bytes in both buffers (in every call recorded: 1278, 1513 or 1670 vertices of this one format):
//     +0 position   +16 normal   +32 tangent   +48 texture coordinates   +64 four weights   +80 four slots, a byte each
// and for each vertex, M being a matrix of four rows:
//     M = ((bone a * w.x + bone b * w.y) + bone c * w.z) + bone d * w.w      the slots' bytes are d, a, b, c in memory
//     out.xyz = (M0 * x + M1 * y) + (M2 * z + M3)                            for all three: the game adds the translation to the
//     out.w = in.x                                                           normal and the tangent too, and leaves x in w
// Only +0 to +47 are written: the output buffer already holds the rest. The game finds both buffers' formats anew for every
// vertex, builds the columns of M from its rows and sums nine dot products, each across a vector.
//
// Here:
//   - out is a sum of M's rows, each times one number of the vertex: no matrix is turned, nothing is added across a vector.
//   - w comes from the vertex, so M's fourth column is never needed: a bone is its twelve other numbers in three vectors,
//     which are blended in 3/4 of the operations and taken apart into four rows once, after the blend.
//   - these bones are made once a call, on first use (a mesh names some 12 of the skeleton's 182). The table of slots starts out
//     pointing at a matrix of NaNs: a vertex with a bone not made yet comes out as a NaN, and one comparison of the results of
//     two vertices, which never jumps after the first few, stands for eight tests of "is it there".
//   - two vertices a pass: one alone is a chain of some 55 cycles and most of the core's window. The lines five vertices on
//     are asked for early: a call streams through 250 KB, half of it lines that are written in part.
//   - all four bones always, as the game does. 57 % of the vertices or more have no third and fourth, but in no order a branch predictor
//     can follow (it would miss at every fourth vertex), and leaving out a product by zero is only the same where no sum is a
//     zero (its sign) and no matrix is infinite: the misses and that test cost what the products would save.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 299,192 cycles against 78,702 (26 %), the mean of twelve calls.
#pragma once

namespace tt::native {

namespace skin_82155A10 {

constexpr uint32_t kStride = 96, kNormal = 16, kTangent = 32, kWeights = 64, kSlots = 80, kAhead = 512;

#if defined(__aarch64__)
// Four lanes of a:b from lane K of a on.
template <int K>
TT_INLINE f4 ext(f4 a, f4 b) { return simde__m128_from_neon_f32(vextq_f32(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b), K)); }
// a with b's first lane as its fourth.
TT_INLINE f4 put_w(f4 a, f4 b) { return simde__m128_from_neon_f32(vcopyq_laneq_f32(simde__m128_to_neon_f32(a), 3, simde__m128_to_neon_f32(b), 0)); }
TT_INLINE void prefetch_write(uint8_t* p) { __builtin_prefetch(p, 1, 3); }
#else
template <int K>
TT_INLINE f4 ext(f4 a, f4 b) { return simde_mm_castsi128_ps(simde_mm_alignr_epi8(simde_mm_castps_si128(b), simde_mm_castps_si128(a), 4 * K)); }
TT_INLINE f4 put_w(f4 a, f4 b) { return simde_mm_insert_ps(a, b, 0x30); }
TT_INLINE void prefetch_write(uint8_t*) {}
#endif

// A matrix without its fourth column: row 0 and row 1's x; row 1's y, z and row 2's x, y; row 2's z and row 3.
struct alignas(16) Bone {
  float v[12];
};
struct Bones {
  const Bone* of[256];  // by slot
  Bone none;
  uint32_t made = 0;
  Bone bone[256];

  Bones() {
    for (float& f : none.v) f = std::bit_cast<float>(0x7FC00000u);
    for (const Bone*& p : of) p = &none;
  }
};

// The bones of a vertex, the four bytes at +80 as they lie in memory.
[[gnu::noinline, gnu::cold]] inline void Make(Bones& b, uint8_t* base, uint32_t matrices, uint32_t remap, uint32_t slots) {
  for (int i = 0; i < 4; ++i, slots >>= 8) {
    const uint32_t slot = slots & 0xFFu;
    if (b.of[slot] != &b.none) continue;
    const uint8_t* m = at(base, (matrices + (ld16(at(base, remap + 2 * slot)) << 6)) & ~15u);
    Bone& to = b.bone[b.made++];
    for (int row = 0; row < 4; ++row)
      for (int k = 0; k < 3; ++k) to.v[3 * row + k] = ldf(m + 16 * row + 4 * k);
    b.of[slot] = &to;
  }
}

struct Matrix {
  f4 r0, r1, r2, r3;
};
TT_INLINE f4 Row(const Bone* b, int k) { return simde_mm_load_ps(b->v + 4 * k); }

TT_INLINE Matrix Blend(const Bones& bones, uint32_t slots, f4 w) {
  const Bone* const d = bones.of[slots & 0xFFu];
  const Bone* const a = bones.of[(slots >> 8) & 0xFFu];
  const Bone* const b = bones.of[(slots >> 16) & 0xFFu];
  const Bone* const c = bones.of[slots >> 24];
  f4 m[3];
  for (int k = 0; k < 3; ++k)
    m[k] = add(add(add(mulk<0>(Row(a, k), w), mulk<1>(Row(b, k), w)), mulk<2>(Row(c, k), w)), mulk<3>(Row(d, k), w));
  return {m[0], ext<3>(m[0], m[1]), ext<2>(m[1], m[2]), ext<1>(m[2], m[2])};
}
TT_INLINE f4 Transform(const Matrix& m, f4 v) {
  return add(add(mulk<0>(m.r0, v), mulk<1>(m.r1, v)), add(mulk<2>(m.r2, v), m.r3));
}
TT_INLINE uint32_t Slots(const uint8_t* v) {
  uint32_t s;
  std::memcpy(&s, v + kSlots, 4);
  return s;
}

// Two vertices. False, and nothing written: a NaN came out and check was asked for.
TT_INLINE bool Pair(const Bones& bones, const uint8_t* v0, const uint8_t* v1, uint8_t* o0, uint8_t* o1, bool check) {
  for (uint32_t k = kAhead; k < kAhead + 2 * kStride; k += 64) prefetch(v0 + k), prefetch_write(o0 + k);
  const Matrix m0 = Blend(bones, Slots(v0), ld(v0 + kWeights));
  const f4 p0 = ldraw(v0), n0 = ldraw(v0 + kNormal), t0 = ldraw(v0 + kTangent);
  const f4 P0 = Transform(m0, swap(p0)), N0 = Transform(m0, swap(n0)), T0 = Transform(m0, swap(t0));
  const Matrix m1 = Blend(bones, Slots(v1), ld(v1 + kWeights));
  const f4 p1 = ldraw(v1), n1 = ldraw(v1 + kNormal), t1 = ldraw(v1 + kTangent);
  const f4 P1 = Transform(m1, swap(p1)), N1 = Transform(m1, swap(n1)), T1 = Transform(m1, swap(t1));
  if (__builtin_isunordered(get<0>(P0), get<0>(P1))) [[unlikely]]
    if (check) return false;
  straw(o0, put_w(swap(P0), p0)), straw(o0 + kNormal, put_w(swap(N0), n0)), straw(o0 + kTangent, put_w(swap(T0), t0));
  straw(o1, put_w(swap(P1), p1)), straw(o1 + kNormal, put_w(swap(N1), n1)), straw(o1 + kTangent, put_w(swap(T1), t1));
  return true;
}

// ---- the vertex buffer object ----------------------------------------------------------------------------------------------
//   +8 -> its format's channels, a bit each   +16 -> Direct3D's buffer, its address at +12 (two tag bits)   +24 the vertex at hand
//   +28 the first   +32 each channel's offset   +62 "has positions"   +92, +148 bytes of a position, a tangent
//   +212 stride   +216, +217 normals, tangents packed in a word   +219 locked   +220 by which thread
struct Buffer {
  uint8_t* p;
  uint32_t first;
  bool usable, locked;

  Buffer(uint8_t* base, uint32_t ea) : p(at(base, ea)), first(0), usable(false), locked(p[219] != 0) {
    constexpr uint32_t kChannels = 0x400Fu;  // position, weights, slots, normal; tangent
    if ((ld32(at(base, ld32(p + 8))) & kChannels) != kChannels || ld32(p + 212) != kStride) return;
    if (p[32] != 0 || p[33] != kWeights || p[34] != kSlots || p[35] != kNormal || p[46] != kTangent) return;
    if (p[62] == 0 || p[216] != 0 || p[217] != 0 || ld32(p + 92) != 16 || ld32(p + 148) != 16) return;
    if (locked) {
      first = ld32(p + 28);
    } else {
      const uint32_t d3d = ld32(p + 16);
      if (d3d == 0) return;
      first = ld32(at(base, d3d + 12)) & ~3u;
    }
    usable = (first & 15u) == 0;
  }
  void Lock(uint8_t* base, uint32_t r13) {
    if (locked) return;
    st32(p + 28, first), st32(p + 220, ld32(at(base, ld32(at(base, r13 + 256)) + 332)));
    p[219] = 1;
  }
};

}  // namespace skin_82155A10

// Declined, before anything is written, and never in a call recorded: no vertices, another vertex format, a buffer without memory
// or not on 16 bytes, buffers that overlap in part, and the game's other way to lock a buffer (the byte at 0x826167EC).
inline bool n_82155A10(PPCContext& ctx, uint8_t* base) {
  using namespace skin_82155A10;
  const int32_t count = ctx.r8.s32;
  const uint32_t source = ctx.r3.u32, target = ctx.r9.u32 != 0 ? ctx.r9.u32 : source;
  if (count <= 0 || *at(base, 0x826167ECu) != 0) return false;
  Buffer in(base, source), out(base, target);
  const uint32_t size = uint32_t(count) * kStride;
  if (!in.usable || !out.usable || (in.first != out.first && in.first - out.first + size - 1 < 2 * size - 1)) return false;

  in.Lock(base, ctx.r13.u32), out.Lock(base, ctx.r13.u32);
  ctx.fpscr.enableFlushMode();
  const uint32_t matrices = ctx.r4.u32, remap = ctx.r6.u32;
  Bones bones;
  const uint8_t* v = at(base, in.first);
  uint8_t* o = at(base, out.first);
  const uint8_t* const end = v + size;
  const uint8_t* made = nullptr;  // the pair whose bones are there for certain: its NaNs are its own
  while (v + kStride < end) {
    if (!Pair(bones, v, v + kStride, o, o + kStride, v != made)) [[unlikely]] {
      Make(bones, base, matrices, remap, Slots(v)), Make(bones, base, matrices, remap, Slots(v + kStride));
      made = v;
      continue;
    }
    v += 2 * kStride, o += 2 * kStride;
  }
  if (v != end) {
    Make(bones, base, matrices, remap, Slots(v));
    Pair(bones, v, v, o, o, false);
  }
  st32(in.p + 24, in.first + size), st32(out.p + 24, out.first + size);
  card(base, source, 224), card(base, target, 224), card(base, out.first, size);
  return true;
}

}  // namespace tt::native

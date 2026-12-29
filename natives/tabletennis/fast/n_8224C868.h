// sub_8224C868 - one DOF of an animation frame read back from the skeleton's pose: the reverse of sub_8224CDE8.
//
//   r3 = the DOF, r5 = the pose (r4: not used). Returns nothing. Called for each DOF of a frame. (The objects: anim_frame.h.)
//
//     the bone with the DOF's id (none: nothing to do)
//     translation:   the DOF = the matrix's fourth row, if the bone may move (its flags & 0x380), or for bone 0 of a skeleton whose
//                    flag 1 is set
//     rotation:      the DOF = the quaternion of the matrix, if the bone may turn (its flags & 0xF) or that flag is set
//     otherwise:     the DOF at rest (0 0 0, or 0 0 0 1)
//
// The game searches the table of 182 bones, builds the quaternion on its stack through a jump table and a call for the square
// root, and sets the DOF through a pointer, which copies it from there.
//
// Here:
//   - The table's next entry is looked at first (Finder, anim_frame.h), vtable, type and id are one load.
//   - The three rows are loaded whole. The differences and the sums of the elements across the diagonal are one vector
//     subtraction and one addition, in the order x y z: the usual case (the trace is greatest) is then one multiplication and one
//     store; the three others take their places from the same two vectors.
//   - The quaternion goes from the register into the DOF.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 72 cycles against 34 (47 %) where the next entry is the bone's; the one call measured that takes the
// binary search 155 against 212.
#pragma once
#include "cpu/hot/natives/anim_frame.h"

namespace tt::native {

namespace pose_8224C868 {
using namespace anim;

inline Finder finder;

// The quaternion of the matrix at m. The part that is largest comes from the diagonal, the other three from it: a quarter over it
// (a number of the game's data, not of its code: read each time) times a sum or difference across the diagonal.
TT_INLINE f4 QuatOf(const uint8_t* m, float quarter) {
#if defined(__aarch64__)
  const float32x4_t r0 = simde__m128_to_neon_f32(ld(m)), r1 = simde__m128_to_neon_f32(ld(m + 16)), r2 = simde__m128_to_neon_f32(ld(m + 32));
  // m12 m20 m01, m21 m02 m10
  const float32x4_t above = vcopyq_laneq_f32(vzip1q_f32(vdupq_laneq_f32(r1, 2), r2), 2, r0, 1);
  const float32x4_t below = vcopyq_laneq_f32(vcopyq_laneq_f32(vdupq_laneq_f32(r2, 1), 1, r0, 2), 2, r1, 0);
  const float m00 = vgetq_lane_f32(r0, 0), m11 = vgetq_lane_f32(r1, 1), m22 = vgetq_lane_f32(r2, 2);
  const f4 by = simde__m128_from_neon_f32(vsubq_f32(above, below));
#else
  const float m00 = ldf(m), m11 = ldf(m + 20), m22 = ldf(m + 40);
  const f4 above = make(ldf(m + 24), ldf(m + 32), ldf(m + 4), 0), below = make(ldf(m + 36), ldf(m + 8), ldf(m + 16), 0);
  const f4 by = sub(above, below);
#endif
  const float trace = (m00 + m11) + m22;
  // Every comparison with a NaN is false: that is the way the game goes then, too.
  int largest;
  if (trace >= m00 && trace >= m11) [[likely]] largest = trace >= m22 ? 3 : 2;
  else if (!(trace >= m00) && m00 >= m11) largest = m00 >= m22 ? 0 : 2;
  else largest = m11 >= m22 ? 1 : 2;

  if (largest == 3) [[likely]] {
    const float w = __builtin_sqrtf(trace + 1.0f) * 0.5f;
    const f4 v = mul(by, splat(quarter / w));
#if defined(__aarch64__)
    return simde__m128_from_neon_f32(vsetq_lane_f32(w, simde__m128_to_neon_f32(v), 3));
#else
    return make(get<0>(v), get<1>(v), get<2>(v), w);
#endif
  }
#if defined(__aarch64__)
  const f4 sum = simde__m128_from_neon_f32(vaddq_f32(above, below));
#else
  const f4 sum = add(above, below);
#endif
  const float s = __builtin_sqrtf(fused(largest == 0 ? m00 : largest == 1 ? m11 : m22, 2.0f, -trace) + 1.0f) * 0.5f;
  const float k = quarter / s;
  const f4 t = mul(sum, splat(k)), d = mul(by, splat(k));
  if (largest == 0) return make(s, get<2>(t), get<1>(t), get<0>(d));
  if (largest == 1) return make(get<2>(t), s, get<0>(t), get<1>(d));
  return make(get<1>(t), get<0>(t), s, get<2>(d));
}

}  // namespace pose_8224C868

inline bool n_8224C868(PPCContext& ctx, uint8_t* base) {
  using namespace pose_8224C868;
  const uint32_t dof = ctx.r3.u32;
  uint8_t* const to = at(base, dof);
  const uint64_t head = ld64(to);
  const uint32_t type = KeyOf(head) >> 16, id = uint32_t(head) & 0xFFFFu, kind = ClassOf(head);
  if (type > 1) [[unlikely]] return true;
  const uint8_t* const pose = at(base, ctx.r5.u32);
  const uint8_t* const skeleton = at(base, ld32(pose + 4));
  const int32_t bone = FindBone(base, skeleton, id, finder);
  if (bone < 0) [[unlikely]] return true;
  const uint32_t matrix = ld32(pose + 12) + uint32_t(bone) * 80;
  const uint8_t* const from = at(base, matrix);
  const bool whole = skeleton[23] & 1;
  const uint32_t may = ld32(from + 72);

  if (type == 0 ? !((whole && id == 0) || (may & 0x380)) : !(whole || (may & 0xF))) {
    if (kind == kTranslation) {
      std::memset(to + 16, 0, 12);
    } else if (kind == kRotation) {
      st(to + 16, make(0.0f, 0.0f, 0.0f, 1.0f));
    } else [[unlikely]] {
      CallVirtual(ctx, base, dof, kReset, 0, 0, ctx.f1.f64, 160);
      return true;
    }
    card(base, dof + 16, 16);
  } else if (type == 0) {
    if (kind != kTranslation) [[unlikely]] {
      CallVirtual(ctx, base, dof, kSetVector, matrix + 48, 0, ctx.f1.f64, 160);
      return true;
    }
    const uint32_t value = (dof + 16) & ~15u;
    straw(at(base, value), ldraw(at(base, (matrix + 48) & ~15u)));
    CardOf(base, value);
  } else {
    ctx.fpscr.disableFlushMode();
    const f4 q = QuatOf(from, ldf(at(base, 0x825D80F8u)));
    if (kind != kRotation) [[unlikely]] {
      const uint32_t mine = ctx.r1.u32 - 160 + 96;  // the game's own place for it
      st(at(base, mine), q);
      CallVirtual(ctx, base, dof, kSetMatrixQuat, mine, 0, ctx.f1.f64, 160);
      return true;
    }
    st(to + 16, q);
    card(base, dof + 16, 16);
  }
  return true;
}

}  // namespace tt::native

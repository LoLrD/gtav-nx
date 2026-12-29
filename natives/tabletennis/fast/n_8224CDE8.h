// sub_8224CDE8 - one DOF of an animation frame put into the skeleton's pose: a translation or a rotation into its bone's matrix.
//
//   r3 = the DOF, r5 = the pose (r4: not used). Returns nothing. The caller goes through a frame's DOFs, some 300 in a match,
//   and makes this call for each. (The objects: anim_frame.h.)
//
//     the bone with the DOF's id (none: nothing to do)
//     translation:   the matrix's fourth row = the value, all four words
//     rotation:      the matrix's three rows = the quaternion's; their fourth words stay as they are
//
// The game asks a binary search over 182 bones for the id (seven probes), asks the DOF through a pointer where its value is, and
// calls the conversion with some thirty scalar steps and nine stores. (Its tests of the bone's flags cannot fail: the compiler
// or-ed the wanted bits in first. They are not here.)
//
// Here:
//   - DOFs come in the order of their ids and the table is sorted by id: the next entry is looked at first (Finder, anim_frame.h).
//     It is the right one 277 times of 299.
//   - Vtable, type and id are one load; a DOF of the two known classes has its value at +16.
//   - The rotation is four multiplications of vectors. The products of a quaternion's parts, taken in the order yz, zx, xy, need one
//     shuffle to make each side, and the three groups of the matrix (above, on and below the diagonal) fall out as whole registers.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 69 cycles against 32 (47 %) where the next entry is the bone's; further on 69 to 73 against 42 to 45;
// where it takes the binary search 87 against 134.
#pragma once
#include "cpu/hot/natives/anim_frame.h"

namespace tt::native {

namespace pose_8224CDE8 {
using namespace anim;

inline Finder finder;

// The rows of the matrix of a quaternion (x, y, z, w), after scaling by the square root of two:
//   1 - (zz + yy)   xy + zw        zx - yw
//   xy - zw         1 - (xx + zz)  yz + xw
//   zx + yw         yz - xw        1 - (yy + xx)
TT_INLINE void SetRotation(uint8_t* m, const uint8_t* value) {
#if defined(__aarch64__)
  const float32x4_t q = vmulq_n_f32(simde__m128_to_neon_f32(ld(value)), 0x1.6a09e6p+0f);
  const float32x4_t next = vreinterpretq_f32_f64(vzip1q_f64(vreinterpretq_f64_f32(vextq_f32(q, q, 1)), vreinterpretq_f64_f32(q)));  // y z x y
  const float32x4_t after = vextq_f32(next, next, 1);                                                                                // z x y y
  const float32x4_t xy_yz_zx = vmulq_f32(q, next), zw_xw_yw = vmulq_laneq_f32(after, q, 3);
  const auto raw = [](float32x4_t v) { return vreinterpretq_f32_u8(vrev32q_u8(vreinterpretq_u8_f32(v))); };
  const float32x4_t m01_m12_m20 = raw(vaddq_f32(xy_yz_zx, zw_xw_yw)), m10_m21_m02 = raw(vsubq_f32(xy_yz_zx, zw_xw_yw));
  const float32x4_t m11_m22_m00 = raw(vsubq_f32(vdupq_n_f32(1.0f), vaddq_f32(vmulq_f32(q, q), vmulq_f32(after, after))));
  const float32x4_t below = vzip1q_f32(m10_m21_m02, m11_m22_m00);  // m10 m11 m21 m22
  const auto one = [&](uint32_t at, float32x4_t v, auto lane) { vst1q_lane_f32(reinterpret_cast<float*>(m + at), v, decltype(lane)::value); };
  const auto two = [&](uint32_t at, float32x4_t v, auto half) { vst1q_lane_f64(reinterpret_cast<double*>(m + at), vreinterpretq_f64_f32(v), decltype(half)::value); };
  using L0 = std::integral_constant<int, 0>;
  using L1 = std::integral_constant<int, 1>;
  using L2 = std::integral_constant<int, 2>;
  two(0, vcopyq_laneq_f32(m11_m22_m00, 3, m01_m12_m20, 0), L1{}), one(8, m10_m21_m02, L2{});
  two(16, below, L0{}), one(24, m01_m12_m20, L1{});
  one(32, m01_m12_m20, L2{}), two(36, below, L1{});
#else
  const f4 q = mul(ld(value), splat(0x1.6a09e6p+0f));
  const float x = get<0>(q), y = get<1>(q), z = get<2>(q), w = get<3>(q);
  stf(m, 1.0f - (z * z + y * y)), stf(m + 4, x * y + z * w), stf(m + 8, z * x - y * w);
  stf(m + 16, x * y - z * w), stf(m + 20, 1.0f - (z * z + x * x)), stf(m + 24, y * z + x * w);
  stf(m + 32, z * x + y * w), stf(m + 36, y * z - x * w), stf(m + 40, 1.0f - (y * y + x * x));
#endif
}

}  // namespace pose_8224CDE8

inline bool n_8224CDE8(PPCContext& ctx, uint8_t* base) {
  using namespace pose_8224CDE8;
  const uint32_t dof = ctx.r3.u32;
  const uint64_t head = ld64(at(base, dof));
  const uint32_t type = KeyOf(head) >> 16;
  if (type > 1) [[unlikely]] return true;
  const uint8_t* const pose = at(base, ctx.r5.u32);
  const int32_t bone = FindBone(base, at(base, ld32(pose + 4)), uint32_t(head) & 0xFFFFu, finder);
  if (bone < 0) [[unlikely]] return true;
  const uint32_t matrix = ld32(pose + 12) + uint32_t(bone) * 80;

  uint32_t value = dof + 16;
  if (ClassOf(head) != (type == 0 ? kTranslation : kRotation)) [[unlikely]]
    value = CallVirtual(ctx, base, dof, type == 0 ? kGetVector : kGetQuat, 0, 0, ctx.f1.f64, 128);
  if (type == 0) {
    const uint32_t row = (matrix + 48) & ~15u;
    straw(at(base, row), ldraw(at(base, value & ~15u)));
    CardOf(base, row);
  } else {
    ctx.fpscr.disableFlushMode();
    SetRotation(at(base, matrix), at(base, value));
    card(base, matrix, 44);
  }
  return true;
}

}  // namespace tt::native

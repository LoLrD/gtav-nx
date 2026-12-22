#pragma once

#include "gtav_guest.h"

#include "cpu/banjo_hot_common.h"

#include <cstdint>

#if defined(__aarch64__)
#include <arm_neon.h>

namespace gtav::physics {

using guest::Get;
using guest::Get16;
using guest::Host;
using guest::Put;
using guest::Put16;

using V = float32x4_t;
using Mask = uint32x4_t;

struct V3 {
  V x, y, z;
};

struct V4 {
  V x, y, z, w;
};

inline V LoadV(const uint8_t* p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }
inline void StoreV(uint8_t* p, V v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }
inline V Splat(float f) { return vdupq_n_f32(f); }
inline V SplatBits(uint32_t u) { return vreinterpretq_f32_u32(vdupq_n_u32(u)); }
inline Mask Bits(V v) { return vreinterpretq_u32_f32(v); }
inline V Floats(Mask v) { return vreinterpretq_f32_u32(v); }

inline V Fma(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmaq_f32(c, a, b);
#else
  return vaddq_f32(vmulq_f32(a, b), c);
#endif
}

inline V Fnms(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmsq_f32(c, a, b);
#else
  return vsubq_f32(c, vmulq_f32(a, b));
#endif
}

inline V Nmsub(V a, V b, V c) { return vnegq_f32(Fma(a, b, vnegq_f32(c))); }

inline V Reciprocal(V x) {
#if defined(REX_VMX_FAST_ESTIMATES)
  V e = vrecpeq_f32(x);
  e = vmulq_f32(e, vrecpsq_f32(x, e));
#if !defined(REX_VMX_ESTIMATE_ONE_STEP)
  e = vmulq_f32(e, vrecpsq_f32(x, e));
#endif
  return e;
#else
  return vdivq_f32(vdupq_n_f32(1.0f), x);
#endif
}

inline V Dot3(V a, V b) {
  const V p = vmulq_f32(a, b);
  const V zero = vdupq_n_f32(0.0f);
  const float32x2_t yx = vrev64_f32(vget_low_f32(p));
  const float32x2_t z = vext_f32(vget_low_f32(zero), vget_high_f32(p), 1);
  const float32x2_t sums = vpadd_f32(z, yx);
  return vdupq_lane_f32(vpadd_f32(sums, sums), 0);
}

inline V Yzxw(V v) {
  static constexpr uint8_t kOrder[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
  return vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_f32(v), vld1q_u8(kOrder)));
}

inline V Zxyw(V v) {
  static constexpr uint8_t kOrder[16] = {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15};
  return vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_f32(v), vld1q_u8(kOrder)));
}

inline V SumSquares(const V3& d) {
  return vaddq_f32(vmulq_f32(d.z, d.z), vaddq_f32(vmulq_f32(d.x, d.x), vmulq_f32(d.y, d.y)));
}

inline V3 Splat3(V v) { return {vdupq_laneq_f32(v, 0), vdupq_laneq_f32(v, 1), vdupq_laneq_f32(v, 2)}; }

inline V4 Transpose(V a, V b, V c, V d) {
  const float64x2_t p = vreinterpretq_f64_f32(vtrn1q_f32(a, b)), q = vreinterpretq_f64_f32(vtrn2q_f32(a, b));
  const float64x2_t r = vreinterpretq_f64_f32(vtrn1q_f32(c, d)), s = vreinterpretq_f64_f32(vtrn2q_f32(c, d));
  return {vreinterpretq_f32_f64(vtrn1q_f64(p, r)), vreinterpretq_f32_f64(vtrn1q_f64(q, s)),
          vreinterpretq_f32_f64(vtrn2q_f64(p, r)), vreinterpretq_f32_f64(vtrn2q_f64(q, s))};
}

inline V Rows3(V v, V a, V b, V c) {
  const V p = vmulq_f32(v, b);
  const V4 t = Transpose(vmulq_f32(v, a), p, vmulq_f32(v, c), p);
  return vaddq_f32(vaddq_f32(vdupq_n_f32(0.0f), t.z), vaddq_f32(t.y, t.x));
}

inline uint32_t LaneBits(uint16x4_t m) {
  return uint32_t(((vget_lane_u64(vreinterpret_u64_u16(m), 0) & 0x0008000400020001ull) * 0x0001000100010001ull) >> 48);
}

inline uint32_t LaneBits(Mask m) { return LaneBits(vmovn_u32(m)); }

inline bool Uniform(V v) {
  const Mask u = Bits(v);
  return vminvq_u32(vceqq_u32(u, vdupq_laneq_u32(u, 0))) != 0;
}

}  // namespace gtav::physics
#endif

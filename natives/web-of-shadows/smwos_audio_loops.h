// Spider-Man: Web of Shadows (smwos-nx, GPL-3.0; XDK 2.0.6995): the three hottest loops of its statically linked sound
// mixer (XAudio by the look of it: the image links the XAUD library; not proven). Reference code, not built: see
// natives/README.md. Port 1161 (2026-12-26): written anew after smwos-nx's app/src/cpu/smwos_audio_native.h, with what
// that one leaves open put right:
//   - every register the original loop leaves is left the same (the peer jumped past the mix loops with r10, r11 and the
//     ramped gains still at their first values);
//   - each loop sets the float mode the original's instructions set (the peer's biquad and resampler set none, so a
//     denormal could be flushed by the mode the code before them had left);
//   - no turns at all is no turn (the peer's do / while made 4,294,967,296 of them);
//   - each declines where its ranges overlap or run past the end of the address space.
//
// They are LOOPS of larger functions, not whole functions: put each at its loop's head in the generated function (a
// post-codegen step, as tools/hook_interp.py's advice for a mid-function hook; REX_LEAF_LOCAL registers by their local
// names), and jump past the original loop where it returns true:
//
//   sub_82A68778, at loc_82A687A4 (r11 = samples, r6 = how many, r4 = 4 coefficients, r5 = where the end address goes)
//     if (xaudio_loops::Biquad(base, ctx.fpscr, ctx.r11, ctx.r6, ctx.r4, ctx.r5, ctx.f0, ctx.f11, ctx.f13, ctx.f10,
//                              ctx.f12)) goto loc_82A687DC;
//   sub_82A63050, at loc_82A630AC (one gain) and loc_82A63184 (a ramp); r11 = source + 32, r10 = destination + 48,
//   r3 = the source's end
//     if (xaudio_loops::Mix(base, ctx.fpscr, ctx.r11, ctx.r10, ctx.r3, ctx.v0)) goto after the loop;
//     if (xaudio_loops::MixRamp(base, ctx.fpscr, ctx.r11, ctx.r10, ctx.r3, ctx.v11, ctx.v0, ctx.v13, ctx.v12, ctx.v63))
//       goto after the loop;
//   sub_82A6C428, after its `beq cr6, loc_82A6C6BC` (no turns); r11 = position 16.16, r9 = step, r8 = 16-bit big-endian
//   samples, r10 = floats out, r7 = turns of four outputs
//     if (xaudio_loops::Resample(base, ctx.fpscr, ctx.r11, ctx.r9, ctx.r8, ctx.r10, ctx.r7)) goto loc_82A6C6BC;
//
// Left different: cr6 after the loop (its last compare; nothing after any of the three reads it) and the vectors the
// mix loads its samples into (dead there too). Check that in your game's listing.
//
// The same operations in the same order as the instructions: fmadds rounded once (the console's; a build that computes
// it as a double and rounds again differs in halfway cases: tools/fma_single.py), vmaddfp fused as REX_VMX_FUSED_MADD
// says. Proven on the PC by tools/tests/natives_audio_loops_test.cpp: against a model of the original loops one
// instruction at a time, 60,000 random calls, the plain form and the NEON form (through simde), 0 differences. Not run in
// the game. The peer measured 15 of its audio thread's 32 ms a frame in these three loops in big fights.
//
// Needs banjo::hot::Raw and banjo::hot::Card (app/src/cpu/banjo_hot_common.h).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace xaudio_loops {

[[gnu::always_inline]] inline float LoadF(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  v = __builtin_bswap32(v);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
[[gnu::always_inline]] inline void StoreF(uint8_t* p, float f) {
  uint32_t v;
  std::memcpy(&v, &f, 4);
  v = __builtin_bswap32(v);
  std::memcpy(p, &v, 4);
}

// Four floats in guest order.
#if defined(__aarch64__)
using V4 = float32x4_t;
[[gnu::always_inline]] inline V4 Load4(const uint8_t* p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }
[[gnu::always_inline]] inline void Store4(uint8_t* p, V4 v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }
[[gnu::always_inline]] inline V4 Add(V4 a, V4 b) { return vaddq_f32(a, b); }
[[gnu::always_inline]] inline V4 Madd(V4 a, V4 b, V4 c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmaq_f32(c, a, b);
#else
  return vaddq_f32(vmulq_f32(a, b), c);
#endif
}
// A register of the context: guest element 0 in lane 3.
[[gnu::always_inline]] inline V4 FromReg(const float* f) {
  const V4 r = vrev64q_f32(vld1q_f32(f));
  return vextq_f32(r, r, 2);
}
[[gnu::always_inline]] inline void ToReg(float* f, V4 v) {
  const V4 r = vrev64q_f32(v);
  vst1q_f32(f, vextq_f32(r, r, 2));
}
#else
struct V4 {
  float f[4];
};
[[gnu::always_inline]] inline V4 Load4(const uint8_t* p) {
  return {{LoadF(p), LoadF(p + 4), LoadF(p + 8), LoadF(p + 12)}};
}
[[gnu::always_inline]] inline void Store4(uint8_t* p, V4 v) {
  for (int k = 0; k < 4; ++k) StoreF(p + 4 * k, v.f[k]);
}
[[gnu::always_inline]] inline V4 Add(V4 a, V4 b) {
  for (int k = 0; k < 4; ++k) a.f[k] = a.f[k] + b.f[k];
  return a;
}
[[gnu::always_inline]] inline V4 Madd(V4 a, V4 b, V4 c) {
  for (int k = 0; k < 4; ++k) {
#if defined(REX_VMX_FUSED_MADD)
    a.f[k] = std::fma(a.f[k], b.f[k], c.f[k]);
#else
    const float m = a.f[k] * b.f[k];
    a.f[k] = m + c.f[k];
#endif
  }
  return a;
}
[[gnu::always_inline]] inline V4 FromReg(const float* f) { return {{f[3], f[2], f[1], f[0]}}; }
[[gnu::always_inline]] inline void ToReg(float* f, V4 v) {
  for (int k = 0; k < 4; ++k) f[k] = v.f[3 - k];
}
#endif

// [a, a + n) in one piece of host memory (Windows moves the addresses from 0xE0000000 on by a page).
[[gnu::always_inline]] inline bool Straight(uint32_t a, uint64_t n) {
  const uint64_t end = uint64_t(a) + n;
  return end <= 0xFFFFFFFFull && (a >= 0xE0000000u || end <= 0xE0000000ull);
}
[[gnu::always_inline]] inline bool Apart(uint32_t a, uint64_t n, uint32_t b, uint64_t m) {
  return uint64_t(a) + n <= b || uint64_t(b) + m <= a;
}

// y = c2 * y1 + (c3 * y2 + (c0 * (x + x2) + c1 * x1)), in place. x1 / x2 = the last two inputs, y1 / y2 the last two
// outputs. The end address goes to [r5], which may be anywhere outside the samples and the coefficients.
template <class FPSCR, class GPR, class FPR>
inline bool Biquad(uint8_t* base, FPSCR& fpscr, GPR& r11, const GPR& r6, const GPR& r4, const GPR& r5, FPR& f0, FPR& f11,
                   FPR& f13, FPR& f10, FPR& f12) {
  const uint32_t at = r11.u32, n = r6.u32, coef = r4.u32, end_at = r5.u32;
  const uint64_t bytes = uint64_t(n) * 4;
  if (n == 0 || (at & 3u) || !Straight(at, bytes) || !Straight(coef, 16) || !Straight(end_at, 4) ||
      !Apart(at, bytes, coef, 16) || !Apart(at, bytes, end_at, 4)) [[unlikely]]
    return false;
  fpscr.disableFlushMode();
  const uint8_t* c = ::banjo::hot::Raw(base, coef);
  const float c0 = LoadF(c), c1 = LoadF(c + 4), c2 = LoadF(c + 8), c3 = LoadF(c + 12);
  float x1 = float(f0.f64), x2 = float(f11.f64), y1 = float(f13.f64), y2 = float(f10.f64);
  ::banjo::hot::Card(base, at, uint32_t(bytes));
  uint8_t* s = ::banjo::hot::Raw(base, at);
  for (uint32_t i = 0; i < n; ++i, s += 4) {
    const float x = LoadF(s);
    const float sum = x + x2;
    const float t = std::fma(y2, c3, std::fma(sum, c0, c1 * x1));
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = std::fma(c2, y1, t);
    StoreF(s, y1);
  }
  f0.f64 = f12.f64 = double(x1);
  f11.f64 = double(x2);
  f13.f64 = double(y1);
  f10.f64 = double(y2);
  r11.u64 = uint32_t(at + uint32_t(bytes));
  ::banjo::hot::Card(base, end_at, 4);
  const uint32_t end_be = __builtin_bswap32(r11.u32);
  std::memcpy(::banjo::hot::Raw(base, end_at), &end_be, 4);
  return true;
}

// The mix's turns of 64 bytes: at least one, then while the source is before its end.
[[gnu::always_inline]] inline uint32_t MixTurns(uint32_t src, uint32_t end) {
  return end > src && end - src > 64u ? uint32_t((uint64_t(end - src) + 63u) / 64u) : 1u;
}

template <bool kRamp>
[[gnu::always_inline]] inline void MixRun(uint8_t* d, const uint8_t* s, uint32_t turns, V4 (&g)[4], V4 inc) {
  for (uint32_t t = 0; t < turns; ++t, s += 64, d += 64) {
    for (int k = 0; k < 4; ++k) Store4(d + 16 * k, Madd(Load4(s + 16 * k), g[k], Load4(d + 16 * k)));
    if constexpr (kRamp)
      for (int k = 0; k < 4; ++k) g[k] = Add(g[k], inc);
  }
}

template <class GPR>
[[gnu::always_inline]] inline bool MixRange(const GPR& r11, const GPR& r10, const GPR& r3, uint32_t& src, uint32_t& dst,
                                            uint32_t& turns) {
  if (r11.u32 < 32u || r10.u32 < 48u) return false;
  src = r11.u32 - 32u;
  dst = r10.u32 - 48u;
  turns = MixTurns(src, r3.u32);
  const uint64_t bytes = uint64_t(turns) * 64;
  // (lvx and stvx round the address down: an unaligned pointer keeps the original.)
  return !((src | dst) & 15u) && Straight(src, bytes) && Straight(dst, bytes) && Apart(src, bytes, dst, bytes);
}

// dst += src * v0.
template <class FPSCR, class GPR, class VR>
inline bool Mix(uint8_t* base, FPSCR& fpscr, GPR& r11, GPR& r10, const GPR& r3, const VR& v0) {
  uint32_t src, dst, turns;
  if (!MixRange(r11, r10, r3, src, dst, turns)) [[unlikely]] return false;
  fpscr.enableFlushMode();
  const V4 gain = FromReg(v0.f32);
  V4 g[4] = {gain, gain, gain, gain};
  ::banjo::hot::Card(base, dst, turns * 64u);
  MixRun<false>(::banjo::hot::Raw(base, dst), ::banjo::hot::Raw(base, src), turns, g, gain);
  r11.u64 = r11.u32 + turns * 64u;
  r10.u64 = r10.u32 + turns * 64u;
  return true;
}

// dst += src * gain, the gains of the turn's four vectors in g0-g3, each `inc` more a turn; left at their end values.
template <class FPSCR, class GPR, class VR>
inline bool MixRamp(uint8_t* base, FPSCR& fpscr, GPR& r11, GPR& r10, const GPR& r3, VR& g0, VR& g1, VR& g2, VR& g3,
                    const VR& inc) {
  uint32_t src, dst, turns;
  if (!MixRange(r11, r10, r3, src, dst, turns)) [[unlikely]] return false;
  fpscr.enableFlushMode();
  V4 g[4] = {FromReg(g0.f32), FromReg(g1.f32), FromReg(g2.f32), FromReg(g3.f32)};
  ::banjo::hot::Card(base, dst, turns * 64u);
  MixRun<true>(::banjo::hot::Raw(base, dst), ::banjo::hot::Raw(base, src), turns, g, FromReg(inc.f32));
  ToReg(g0.f32, g[0]);
  ToReg(g1.f32, g[1]);
  ToReg(g2.f32, g[2]);
  ToReg(g3.f32, g[3]);
  r11.u64 = r11.u32 + turns * 64u;
  r10.u64 = r10.u32 + turns * 64u;
  return true;
}

// Linear interpolation of 16-bit samples: out = x0 + (x1 - x0) * fraction, x = sample / 32768, 4 outputs a turn. The
// position is 16.16 and wraps at 32 bits as the original's: a run that would wrap declines.
template <class FPSCR, class GPR>
inline bool Resample(uint8_t* base, FPSCR& fpscr, GPR& r11, const GPR& r9, const GPR& r8, GPR& r10, GPR& r7) {
  const uint32_t pos0 = r11.u32, step = r9.u32, src = r8.u32, out = r10.u32, turns = r7.u32;
  if (turns == 0) return true;
  const uint64_t outputs = uint64_t(turns) * 4;
  const uint64_t last = uint64_t(pos0) + uint64_t(step) * outputs;  // the position after the last turn
  if (last > 0xFFFFFFFFull) [[unlikely]] return false;
  const uint32_t in_first = src + (pos0 >> 16) * 2u;
  const uint64_t in_bytes = ((last >> 16) - (pos0 >> 16)) * 2 + 4;
  if ((src & 1u) || (out & 3u) || in_first < src || !Straight(in_first, in_bytes) || !Straight(out, outputs * 4) ||
      !Apart(in_first, in_bytes, out, outputs * 4)) [[unlikely]]
    return false;
  fpscr.enableFlushMode();
  ::banjo::hot::Card(base, out, uint32_t(outputs * 4));
  const uint8_t* s = ::banjo::hot::Raw(base, in_first) - size_t(pos0 >> 16) * 2;  // sample 0's place
  uint8_t* o = ::banjo::hot::Raw(base, out);
  uint32_t pos = pos0;
#if defined(__aarch64__)
  if (step == 0x10000u && !(pos & 0xFFFFu)) {  // no resampling: x0 + (x1 - x0) * 0 is x0
    const uint8_t* at = s + size_t(pos >> 16) * 2;
    for (uint32_t t = 0; t < turns; ++t, at += 8, o += 16)
      Store4(o, vcvtq_n_f32_s32(vmovl_s16(vreinterpret_s16_u8(vrev16_u8(vld1_u8(at)))), 15));
  } else {
    const uint32_t first[4] = {pos, pos + step, pos + 2 * step, pos + 3 * step};
    uint32x4_t p = vld1q_u32(first);
    const uint32x4_t inc = vdupq_n_u32(step * 4), mask = vdupq_n_u32(0xFFFFu);
    for (uint32_t t = 0; t < turns; ++t, o += 16) {
      uint32_t pair[4];  // each a sample and the one after it
      for (uint32_t k = 0; k < 4; ++k, pos += step) std::memcpy(&pair[k], s + size_t(pos >> 16) * 2, 4);
      const int32x4_t be = vreinterpretq_s32_u8(vrev32q_u8(vreinterpretq_u8_u32(vld1q_u32(pair))));  // x0 high, x1 low
      const V4 x0 = vcvtq_n_f32_s32(vshrq_n_s32(be, 16), 15);
      const V4 x1 = vcvtq_n_f32_s32(vshrq_n_s32(vshlq_n_s32(be, 16), 16), 15);
      const V4 f = vcvtq_n_f32_u32(vandq_u32(p, mask), 16);
      Store4(o, Madd(vsubq_f32(x1, x0), f, x0));
      p = vaddq_u32(p, inc);
    }
  }
#else
  for (uint64_t i = 0; i < outputs; ++i, o += 4, pos += step) {
    const uint8_t* at = s + size_t(pos >> 16) * 2;
    const float x0 = float(int16_t(uint16_t(at[0] << 8 | at[1]))) / 32768.0f;
    const float x1 = float(int16_t(uint16_t(at[2] << 8 | at[3]))) / 32768.0f;
    const float f = float(pos & 0xFFFFu) / 65536.0f;
#if defined(REX_VMX_FUSED_MADD)
    StoreF(o, std::fma(x1 - x0, f, x0));
#else
    const float m = (x1 - x0) * f;
    StoreF(o, m + x0);
#endif
  }
#endif
  r10.u64 = uint32_t(out + uint32_t(outputs * 4));
  r11.u64 = uint32_t(last);
  r7.u64 = 0;
  return true;
}

}  // namespace xaudio_loops

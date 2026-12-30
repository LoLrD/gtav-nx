// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_native_fmod_mix.h. Reference code of
// the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. FMOD Ex: the connection mix 88930660 (out
// += in * levels), the simple low-pass 8893E450 and the resonant low-pass 88940810: 157 instructions a frame to 29, 41
// to 17 (one channel) and 65 to 16 (two), 648 to 144. The first two give the same bits as a copy of the originals
// computing in doubles, the third differs in the last bits: NOT exact against the original (within 2.2e-5 of the
// largest value of a block, 300,000 random calls).
#pragma once

// mf2_nx (2026-12-17, the user: "rewrite mixer code to native + skip float to double conversion by using doubles"):
// the loops of three FMOD mixer functions where the mixer thread spends their time (profile rp1, the square of "Stary
// kraj"), as native code computing in doubles:
//   ConnectionMix62   sub_88930660, the general 6-out 2-in mix (265 of the function's 310 placed samples): a stereo
//                     voice into the 5.1 bus, out[r] += in0 * level[r][0] + in1 * level[r][1];
//   LowpassSimple     sub_8893E450, its mono and stereo loops (all of its samples): two one-pole low-passes in a row;
//   LowpassGeneric    sub_88940810, its per-channel path (a channel count other than 1 / 2 / 6 / 8, or a speaker mask
//                     that leaves a channel out: where its samples are): two second-order stages a channel.
// Each takes a call only in the shape it was written for and returns false otherwise, having touched nothing: the
// caller (mf2_fmod_doubles.cpp) then runs the doubles copy of the whole function, which does every shape.
//
// What they do differently from the recompiled code: the levels, coefficients and filter state are read once and kept
// in registers (the recompiled loops read them from guest memory for every sample, and the low-pass wrote its state
// back every sample), the samples are converted two at a time in the vector unit, the store cards of the output are
// marked once for the block. The values:
//   ConnectionMix62 and LowpassSimple make the same double operations in the same order as the doubles copies: the
//   same bits in guest memory (tools/fp_doubles_test compares them word for word);
//   LowpassGeneric keeps its state in doubles through the block, where the copy rounds it to float through guest
//   memory at every sample: its samples differ from the copy's in the last bits of a float.
// The general registers a caller can read after the call (r3 = 0; r1, r13-r31 untouched), the stores, their cards and
// the anti-denormal global are the same as the recompiled function's.

#include <arm_neon.h>

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>

#include <rex/ppc.h>

namespace mf2::fmod_mix {

inline uint32_t LU(const uint8_t *base, uint32_t ea) {
  uint32_t u;
  std::memcpy(&u, base + ea, 4);
  return __builtin_bswap32(u);
}
inline uint32_t LU16(const uint8_t *base, uint32_t ea) {
  uint16_t u;
  std::memcpy(&u, base + ea, 2);
  return __builtin_bswap16(u);
}
inline float LF(const uint8_t *base, uint32_t ea) {
  const uint32_t u = LU(base, ea);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void Card(uint8_t *base, uint32_t ea) { base[ea >> 12] = 0; }  // the store card (REX_CARD)
// A float store without its card (the caller marks the cards of a run of stores once).
inline void SFPlain(uint8_t *base, uint32_t ea, double d) {
  const float f = float(d);  // rounded where it is stored
  uint32_t u;
  std::memcpy(&u, &f, 4);
  u = __builtin_bswap32(u);
  std::memcpy(base + ea, &u, 4);
}
// The cards of count 4-byte stores, stride bytes apart, from ea up: each store marks the page of its first byte.
inline void CardRun(uint8_t *base, uint32_t ea, uint32_t count, uint32_t stride) {
  if (!count)
    return;
  const uint32_t last = ea + (count - 1) * stride;
  if (stride <= 4096) {
    for (uint32_t page = ea >> 12; page <= last >> 12; ++page)
      base[page] = 0;
  } else {
    for (uint32_t k = 0; k < count; ++k)
      base[(ea + k * stride) >> 12] = 0;
  }
}
// Two big-endian floats of guest memory as two doubles, and back (rounded to float where they are stored).
inline float64x2_t Ld2(const uint8_t *p) {
  uint64_t raw;
  std::memcpy(&raw, p, 8);
  return vcvt_f64_f32(vreinterpret_f32_u8(vrev32_u8(vcreate_u8(raw))));
}
inline void St2(uint8_t *p, float64x2_t d) { vst1_u8(p, vrev32_u8(vreinterpret_u8_f32(vcvt_f32_f64(d)))); }
inline bool Apart(uint32_t a, uint64_t an, uint32_t b, uint64_t bn) { return uint64_t(a) + an <= b || uint64_t(b) + bn <= a; }

// sub_88930660(connection r3, out r4, in r5, out channels r6, in channels r7, frames r8): the general 6-out 2-in loop.
// The connection: the rows (+28) and columns (+30) of its level matrix, a pointer per row to the levels in use (+56),
// the frames left of a level ramp (+112), its volume (+116).
inline bool ConnectionMix62(PPCContext &ctx, uint8_t *base) {
  const uint32_t self = ctx.r3.u32, out = ctx.r4.u32, in = ctx.r5.u32, frames = ctx.r8.u32;
  if (ctx.r6.s32 != 6 || ctx.r7.s32 != 2 || in == 0 || frames == 0)
    return false;
  if (LU16(base, self + 112) != 0)  // a ramp to do first (sub_8892F848)
    return false;
  constexpr float kSmall = std::bit_cast<float>(0x37A7C5ACu);  // the image's 0x88040FD0: a level under it is no level
  const float volume = LF(base, self + 116);
  if (std::fabs(volume) < kSmall)
    return false;  // the function returns at once: the copy does
  const int32_t rows = int16_t(LU16(base, self + 28)), cols = int16_t(LU16(base, self + 30));
  if (rows < 0 || cols > 16)
    return false;
  // The level matrix as the function copies it to its frame: zero where the connection has no row or column.
  float level[6][2];
  for (int32_t r = 0; r < 6; ++r) {
    const uint32_t row = r < rows ? LU(base, self + 56 + 4 * uint32_t(r)) : 0;
    for (int32_t c = 0; c < 2; ++c)
      level[r][c] = (row && c < cols) ? LF(base, row + 4 * uint32_t(c)) : 0.0f;
  }
  // Only left-to-left and right-to-right: the function's four-frames loop with two levels, the copy's.
  bool others_small = std::fabs(level[0][1]) < kSmall && std::fabs(level[1][0]) < kSmall;
  for (int32_t r = 2; r < 6 && others_small; ++r)
    others_small = std::fabs(level[r][0]) < kSmall && std::fabs(level[r][1]) < kSmall;
  if (others_small)
    return false;
  // The recompiled loop reads the two input samples again after each output it stores: the same only when the block
  // it writes is not the one it reads.
  if (!Apart(out, uint64_t(frames) * 24, in, uint64_t(frames) * 8))
    return false;

  float64x2_t la[3], lb[3];
  for (int k = 0; k < 3; ++k) {
    la[k] = vcombine_f64(vdup_n_f64(double(level[2 * k][0])), vdup_n_f64(double(level[2 * k + 1][0])));
    lb[k] = vcombine_f64(vdup_n_f64(double(level[2 * k][1])), vdup_n_f64(double(level[2 * k + 1][1])));
  }
  const uint8_t *src = base + in;
  uint8_t *dst = base + out;
  for (uint32_t i = 0; i < frames; ++i, src += 8, dst += 24) {
    const float64x2_t x = Ld2(src);
    const float64x2_t x0 = vdupq_laneq_f64(x, 0), x1 = vdupq_laneq_f64(x, 1);
    // out[r] = fma(in1, level[r][1], fma(in0, level[r][0], out[r])), rows two at a time
    St2(dst, vfmaq_f64(vfmaq_f64(Ld2(dst), x0, la[0]), x1, lb[0]));
    St2(dst + 8, vfmaq_f64(vfmaq_f64(Ld2(dst + 8), x0, la[1]), x1, lb[1]));
    St2(dst + 16, vfmaq_f64(vfmaq_f64(Ld2(dst + 16), x0, la[2]), x1, lb[2]));
  }
  CardRun(base, out, frames * 6, 4);
  ctx.r3.s64 = 0;
  return true;
}

// sub_8893E450(unit r3, in r4, out r5, frames r6, channels r7): the mono and stereo loops. The unit: the cutoff in use
// and wanted (+280, +284), the speaker mask (+36), a channel's two states (+288 + 8 * channel), the two coefficients
// (+416 the input's share, +420 the state's). eps: the anti-denormal offset the loop adds to the input, its sign
// turned at every frame (a global of the game, written back after the loop).
inline bool LowpassSimple(PPCContext &ctx, uint8_t *base) {
  constexpr uint32_t kEps = 0x890849BCu;
  const uint32_t self = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32, frames = ctx.r6.u32;
  const int32_t channels = ctx.r7.s32;
  if ((channels != 1 && channels != 2) || in == 0 || frames == 0)
    return false;
  if (!(LF(base, self + 280) == LF(base, self + 284)))  // a new cutoff: the coefficients first (sub_8893E380)
    return false;
  const float pass = LF(base, self + 416);
  if (pass == 1.0f || pass == 0.0f || !(pass == pass))  // all through (a copy), nothing through (silence)
    return false;
  const uint32_t all = (1u << channels) - 1;
  if ((LU16(base, self + 36) & all) != all)
    return false;
  // The recompiled loop reads the two coefficients for every frame: the same while the output is not written over them.
  if (!Apart(out, uint64_t(frames) * 4 * uint32_t(channels), self + 416, 8))
    return false;

  const double a = double(pass), b = double(LF(base, self + 420));
  const float eps_in = LF(base, kEps);
  const uint8_t *src = base + in;
  uint8_t *dst = base + out;
  if (channels == 1) {
    double y1 = double(LF(base, self + 288)), y2 = double(LF(base, self + 292)), e = double(eps_in);
    for (uint32_t i = 0; i < frames; ++i, src += 4, dst += 4) {
      uint32_t raw;
      std::memcpy(&raw, src, 4);
      raw = __builtin_bswap32(raw);
      float xf;
      std::memcpy(&xf, &raw, 4);
      const double t = b * y1, u = double(xf) + e;
      e = -e;
      y1 = std::fma(u, a, t);
      y2 = std::fma(b, y2, a * y1);
      const float o = float(y2);
      std::memcpy(&raw, &o, 4);
      raw = __builtin_bswap32(raw);
      std::memcpy(dst, &raw, 4);
    }
    CardRun(base, out, frames, 4);
    SFPlain(base, kEps, e);
    Card(base, kEps);
    SFPlain(base, self + 288, y1);
    SFPlain(base, self + 292, y2);
  } else {
    // lane = channel; a channel's states are (y1, y2) at +288 + 8 * channel
    float64x2_t y1 = vcombine_f64(vdup_n_f64(double(LF(base, self + 288))), vdup_n_f64(double(LF(base, self + 296))));
    float64x2_t y2 = vcombine_f64(vdup_n_f64(double(LF(base, self + 292))), vdup_n_f64(double(LF(base, self + 300))));
    const float64x2_t av = vdupq_n_f64(a), bv = vdupq_n_f64(b);
    float64x2_t e = vdupq_n_f64(double(eps_in));
    for (uint32_t i = 0; i < frames; ++i, src += 8, dst += 8) {
      const float64x2_t u = vaddq_f64(Ld2(src), e);
      e = vnegq_f64(e);
      y1 = vfmaq_f64(vmulq_f64(bv, y1), u, av);   // fma(u, a, b * y1)
      y2 = vfmaq_f64(vmulq_f64(av, y1), bv, y2);  // fma(b, y2, a * y1)
      St2(dst, y2);
    }
    CardRun(base, out, frames * 2, 4);
    SFPlain(base, kEps, vgetq_lane_f64(e, 0));
    Card(base, kEps);
    SFPlain(base, self + 288, vgetq_lane_f64(y1, 0));
    SFPlain(base, self + 292, vgetq_lane_f64(y2, 0));
    SFPlain(base, self + 296, vgetq_lane_f64(y1, 1));
    SFPlain(base, self + 300, vgetq_lane_f64(y2, 1));
  }
  Card(base, self + 288);
  ctx.r3.s64 = 0;
  return true;
}

// sub_88940810(unit r3, in r4, out r5, frames r6, channels r7): its per-channel path. The unit: the resonance in use
// and wanted (+280, +284), the cutoff in use and wanted (+288, +292), the highest cutoff (+296), the speaker mask
// (+36), a channel's four states (+308 + 16 * channel), nine coefficients (+564 .. +596). A channel in the mask is
// filtered, one after the other (the anti-denormal offset's sign turns at every sample filtered); a channel out of the
// mask is copied.
inline bool LowpassGeneric(PPCContext &ctx, uint8_t *base) {
  constexpr uint32_t kEps = 0x89084ABCu;
  const uint32_t self = ctx.r3.u32, in = ctx.r4.u32, out = ctx.r5.u32, frames = ctx.r6.u32;
  const int32_t channels = ctx.r7.s32;
  if (channels < 1 || channels > 16 || in == 0 || frames == 0)
    return false;
  if (!(LF(base, self + 280) == LF(base, self + 284)) || !(LF(base, self + 288) == LF(base, self + 292)))
    return false;  // new settings: the coefficients first (sub_889404F8)
  const uint32_t all = (1u << channels) - 1, mask = LU16(base, self + 36) & all;
  if (mask == 0)
    return false;  // no channel filtered: a copy of the block
  const float cutoff = LF(base, self + 288);
  if (!(cutoff < LF(base, self + 296)) || cutoff < 10.0f)
    return false;  // all through (a copy), nothing through (silence)
  if ((channels == 1 || channels == 2 || channels == 6 || channels == 8) && mask == all)
    return false;  // the function's own loops for these (their operations in another order): the copy
  // The recompiled loop reads the coefficients, the states and the offset from guest memory for every sample: the same
  // while neither block lies over them (the output over any of them, the input over what the loop writes).
  const uint64_t block = uint64_t(frames) * uint32_t(channels) * 4;
  if (!Apart(out, block, self + 308, 292) || !Apart(out, block, kEps, 4) || !Apart(in, block, self + 308, 256) ||
      !Apart(in, block, kEps, 4))
    return false;
  // An output block a few samples off the input one feeds back into it: left to the copy (the same order of loads and
  // stores here, but its state's last bits are not the copy's, and such a loop grows them).
  if (in != out && !Apart(in, block, out, block))
    return false;

  double k[9];
  for (uint32_t i = 0; i < 9; ++i)
    k[i] = double(LF(base, self + 564 + 4 * i));
  const uint32_t stride = 4 * uint32_t(channels);
  double e = double(LF(base, kEps));
  for (uint32_t c = 0; c < uint32_t(channels); ++c) {
    const uint8_t *src = base + in + 4 * c;
    uint8_t *dst = base + out + 4 * c;
    if (!(mask >> c & 1)) {
      for (uint32_t i = 0; i < frames; ++i, src += stride, dst += stride)
        std::memcpy(dst, src, 4);
      CardRun(base, out + 4 * c, frames, stride);
      continue;
    }
    const uint32_t state = self + 308 + 16 * c;
    double s0 = double(LF(base, state)), s1 = double(LF(base, state + 4)), s2 = double(LF(base, state + 8)),
           s3 = double(LF(base, state + 12));
    for (uint32_t i = 0; i < frames; ++i, src += stride, dst += stride) {
      uint32_t raw;
      std::memcpy(&raw, src, 4);
      raw = __builtin_bswap32(raw);
      float xf;
      std::memcpy(&xf, &raw, 4);
      const double u = double(xf) + e;
      e = -e;
      // the first stage's new state, then the second's, then the output
      const double w = std::fma(-k[2], s1, std::fma(-k[1], s0, u * k[0]));
      const double v = std::fma(-k[6], s3, std::fma(-k[5], s2, std::fma(k[4], s1, std::fma(k[3], s0, w))));
      const float o = float(std::fma(k[8], s3, std::fma(k[7], s2, v)));
      s1 = s0;
      s0 = w;
      s3 = s2;
      s2 = v;
      std::memcpy(&raw, &o, 4);
      raw = __builtin_bswap32(raw);
      std::memcpy(dst, &raw, 4);
    }
    CardRun(base, out + 4 * c, frames, stride);
    SFPlain(base, state, s0);
    SFPlain(base, state + 4, s1);
    SFPlain(base, state + 8, s2);
    SFPlain(base, state + 12, s3);
    CardRun(base, state, 4, 4);
    SFPlain(base, kEps, e);
    Card(base, kEps);
  }
  ctx.r3.s64 = 0;
  return true;
}

}  // namespace mf2::fmod_mix

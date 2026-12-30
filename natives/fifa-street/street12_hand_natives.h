// From Street12-NX (github.com/JohnJames29/Street12-NX at b3142d662, GPL-3.0), app/src/cpu/hot/street12_hand_natives.h.
// Reference code of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). FIFA Street (2012),
// fifadllzf.xex.dll, XDK 2.0.20764. EA's audio and animation code: the compressor / limiter 8327DD30, the convolution
// 8326E0A0, the mixes 832734D0 (with a gain ramp) and 83273378, the resampler 83272C30, the skeleton blend 82AA60E8
// (exact = r3). The port fuzzed each against the original, 2,396 to 4,584 calls, 0 differences. They do not write the
// originals' own stack frames (dead after the return): a guard has to leave those out (the port's kDeadFrames in
// banjo_hot_guest.cpp). For other EA games: match by the code, not the address.
#pragma once

// street12-nx (2026-12-24, OLED 768127a7): hand-written natives of fifadllzf.xex.dll's hottest functions in a match.
//
// The profile of that session's matches: EA's audio mixer (a Job Manager thread, above the game's threads) took 60 % of a core
// and sub_8327DD30 23 % of it; RenderThread, the thread that sets the frame rate, 70 % of a core and sub_82AA60E8 13 % of it.
//
//   sub_82AA60E8  the skeleton blend: a pose from two animation samples over a base pose (half floats), then the hierarchy
//   sub_8327DD30  the compressor / limiter: envelope, gain curve, gain smoothing, gain
//   sub_8326E0A0  the convolution's complex multiply and add (one or two impulse responses of 16-bit values)
//   sub_832734D0  mix with a 64-sample gain ramp     sub_83273378  mix with a constant gain
//   sub_83272C30  the linear-interpolation resampler
//
// The same operations as the original, in the same order and rounding (vmaddfp through REX_VMADDFP, scalar fmadds fused once in
// single precision), so the results are the same bits; what goes is the traffic between them: halves expanded one by one through
// memory, lvlx / lvrx pairs, an address mask and a card test per vector, powers computed where the answer is 1, and channels one
// after another where the arithmetic of one sample waits for the last one's (four channels at once here).
//
// The originals' own stack frames (dead after the return) are not written: banjo_hot_guest.cpp's kDeadFrames.
// Included at the end of banjo_hand_natives.h; in the generated files the pch has REX_VMADDFP and the estimates.
#if defined(REX_VMADDFP) && defined(REX_VNMSUBFP) && defined(REX_VRSQRTEFP) && defined(REX_VLOGEFP)

namespace banjo::hand {
namespace s12 {

using F4 = simde__m128;

// Four words of guest memory, word k in lane k.
[[gnu::always_inline]] inline F4 Load(const uint8_t* p) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))));
#else
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi8(simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(p)),
                                                     simde_mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)));
#endif
}
[[gnu::always_inline]] inline void Store(uint8_t* p, F4 v) {
#if defined(__aarch64__)
  vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(simde__m128_to_neon_f32(v))));
#else
  simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(p),
                        simde_mm_shuffle_epi8(simde_mm_castps_si128(v),
                                              simde_mm_setr_epi8(3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12)));
#endif
}
[[gnu::always_inline]] inline F4 Set(float f) { return simde_mm_set1_ps(f); }
template <int A, int B, int C, int D>
[[gnu::always_inline]] inline F4 Pick(F4 x, F4 y) {
  return __builtin_shufflevector(x, y, A, B, C, D);
}
template <int K>
[[gnu::always_inline]] inline F4 Lane(F4 x) {
  return __builtin_shufflevector(x, x, K, K, K, K);
}
// a * b + c rounded once (the scalar fmadds of four lanes; REX_VMADDFP is the vector unit's, two roundings on the PC).
[[gnu::always_inline]] inline F4 Fmadds(F4 a, F4 b, F4 c) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(
      vfmaq_f32(simde__m128_to_neon_f32(c), simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b)));
#else
  alignas(16) float x[4], y[4], z[4];
  simde_mm_store_ps(x, a);
  simde_mm_store_ps(y, b);
  simde_mm_store_ps(z, c);
  for (int k = 0; k < 4; ++k) z[k] = float(REX_FMADDS(double(x[k]), double(y[k]), double(z[k])));
  return simde_mm_load_ps(z);
#endif
}
[[gnu::always_inline]] inline F4 Neg(F4 a) { return simde_mm_xor_ps(a, Set(-0.0f)); }
[[gnu::always_inline]] inline F4 Choose(F4 mask, F4 yes, F4 no) {
#if defined(__aarch64__)
  return simde__m128_from_neon_f32(vbslq_f32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(mask)),
                                             simde__m128_to_neon_f32(yes), simde__m128_to_neon_f32(no)));
#else
  return simde_mm_or_ps(simde_mm_and_ps(mask, yes), simde_mm_andnot_ps(mask, no));
#endif
}
[[gnu::always_inline]] inline void Transpose(F4& a, F4& b, F4& c, F4& d) {
  const F4 t0 = Pick<0, 4, 2, 6>(a, b), t1 = Pick<1, 5, 3, 7>(a, b), t2 = Pick<0, 4, 2, 6>(c, d), t3 = Pick<1, 5, 3, 7>(c, d);
  a = Pick<0, 1, 4, 5>(t0, t2);
  b = Pick<0, 1, 4, 5>(t1, t3);
  c = Pick<2, 3, 6, 7>(t0, t2);
  d = Pick<2, 3, 6, 7>(t1, t3);
}
[[gnu::always_inline]] inline uint32_t Load16(uint8_t* base, uint32_t a) {
  const uint8_t* p = ::banjo::hot::Raw(base, a);
  return uint32_t(p[0]) << 8 | p[1];
}
[[gnu::always_inline]] inline F4 LoadSplat(uint8_t* base, uint32_t a) { return Set(audio_filter::LoadF(::banjo::hot::Raw(base, a))); }

// vupkd3d128 of four half floats at p: exponent 31 is a number, exponent 0 a signed zero (the generated code's expansion).
[[gnu::always_inline]] inline F4 Half4(const uint8_t* p) {
#if defined(__aarch64__)
  const uint32x4_t h = vmovl_u16(vreinterpret_u16_u8(vrev16_u8(vld1_u8(p))));
  const uint32x4_t sign = vshlq_n_u32(vandq_u32(h, vdupq_n_u32(0x8000u)), 16);
  const uint32x4_t mag = vaddq_u32(vshlq_n_u32(vandq_u32(h, vdupq_n_u32(0x7FFFu)), 13), vdupq_n_u32(0x38000000u));
  const uint32x4_t some = vtstq_u32(h, vdupq_n_u32(0x7C00u));
  return simde__m128_from_neon_f32(vreinterpretq_f32_u32(vorrq_u32(vandq_u32(mag, some), sign)));
#else
  alignas(16) uint32_t w[4];
  for (int k = 0; k < 4; ++k) {
    const uint32_t h = uint32_t(p[2 * k]) << 8 | p[2 * k + 1];
    w[k] = (h & 0x8000u) << 16;
    if (h & 0x7C00u) w[k] |= ((h & 0x7FFFu) << 13) + 0x38000000u;
  }
  return simde_mm_load_ps(reinterpret_cast<const float*>(w));
#endif
}

}  // namespace s12

// sub_82AA60E8 (skeleton, a pose, sample A, sample B, -, matrices, -, f1 = weight, f2 = scale). For every bone: scale, rotation
// (quaternion) and translation, each from the two samples or (flag clear) twice from the base pose; blended by the weight, the
// rotation along the shorter arc and normalised; a 3x4 matrix with a 1 in the corner. Then child = child * parent down the list.
namespace n_82AA60E8 {

constexpr uint32_t kMasks = 0x82382060u;     // [0]: 0, [7]: all ones: the originals' vsel masks
constexpr uint32_t kRowMask = 0x83D83960u;   // the rows' fourth word off (made at run time)
constexpr uint32_t kSqrt2 = 0x82313580u;

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace s12;
  if (!On(kMatMul)) [[unlikely]] return false;
  const auto L32 = [&](uint32_t a) { return audio_filter::Load32(base, a); };
  const uint32_t self = ctx.r3.u32, a0 = ctx.r4.u32, b0 = ctx.r5.u32, dst = ctx.r7.u32, sp = ctx.r1.u32;
  const uint32_t pose = L32(ctx.r9.u32 + 44u);
  if (pose == 0u) return false;
  if (*::banjo::hot::Raw(base, self + 16u) != 0 && (ctx.r10.u32 & 0xFFu) != 0u) return false;
  const uint32_t rig = L32(self + 8u), start = L32(self + 4u);
  const uint32_t bones = L32(rig + 8u), all = L32(rig + 12u), flags = L32(rig + 20u), parents = L32(rig + 28u);
  const uint32_t order = L32(rig + 32u), skip = L32(rig + 36u);
  if (all == 0u || all > 1024u || bones > all) [[unlikely]] return false;
  const uint32_t bytes = all << 6;
  if ((dst & 15u) || !detail::Straight(dst, bytes) || !detail::Straight(order, 2u * all + 2u) || !detail::Straight(flags, all) ||
      !detail::Straight(parents, 2u * all + 2u) || !detail::Straight(pose, 20u * bones + 16u) ||
      !detail::Straight(a0, 20u * bones + 32u) || !detail::Straight(b0, 20u * bones + 32u) || !detail::Straight(sp + 44u, 4u))
      [[unlikely]]
    return false;
  if (start != 0u && (!detail::Straight(start, bytes) || audio_filter::Overlap(start, bytes, dst, bytes))) [[unlikely]]
    return false;
  const uint8_t* const ord = ::banjo::hot::Raw(base, order);
  for (uint32_t i = 0; i < bones; ++i)
    if ((uint32_t(ord[2 * i]) << 8 | ord[2 * i + 1]) >= all) [[unlikely]] return false;
  const uint32_t root = uint32_t(ord[2]) << 8 | ord[3];
  if (root >= all) [[unlikely]] return false;
  // The selects' masks, as the original has them in its constants.
  const uint8_t* const masks = ::banjo::hot::Raw(base, kMasks);
  uint64_t m[4];
  std::memcpy(m, masks, 16);
  std::memcpy(m + 2, masks + 112, 16);
  if ((m[0] | m[1]) != 0u || (m[2] & m[3]) != ~uint64_t(0)) [[unlikely]] return false;

  if (!s.Note(sp + 44u, 4u) || !s.Note(dst, bytes)) [[unlikely]] return true;
  s.Hand(kMatMul, all);
  const float weight = float(ctx.f1.f64);
  audio_filter::StoreF(::banjo::hot::Raw(base, sp + 44u), weight);
  ::banjo::hot::Card(base, dst, bytes);
  uint8_t* const out = ::banjo::hot::Raw(base, dst);
  if (start != 0u) std::memcpy(out, ::banjo::hot::Raw(base, start), bytes);

  const uint8_t* const ha = ::banjo::hot::Raw(base, a0);
  const uint8_t* const hb = ::banjo::hot::Raw(base, b0);
  const uint8_t* a = ha + 14;
  const uint8_t* b = hb + 14;
  const uint8_t* p = ::banjo::hot::Raw(base, pose);
  const uint8_t* const fl = ::banjo::hot::Raw(base, flags);
  ctx.fpscr.enableFlushMode();
  const F4 t = Set(weight), one = Set(1.0f), half = Set(0.5f), zero = simde_mm_setzero_ps();
  const F4 row_mask = Load(::banjo::hot::Raw(base, kRowMask)), sqrt2 = Load(::banjo::hot::Raw(base, kSqrt2));
  for (uint32_t i = 0; i < bones; ++i, p += 20) {
    const uint32_t f = fl[i];
    const uint8_t* const sa = (f & 4u) ? a : p;
    const uint8_t* const sb = (f & 4u) ? b : p;
    a += (f & 4u) ? 6 : 0;
    b += (f & 4u) ? 6 : 0;
    const uint8_t* const ra = (f & 1u) ? a : p + 6;
    const uint8_t* const rb = (f & 1u) ? b : p + 6;
    a += (f & 1u) ? 8 : 0;
    b += (f & 1u) ? 8 : 0;
    const uint8_t* const ta = (f & 2u) ? a : p + 14;
    const uint8_t* const tb = (f & 2u) ? b : p + 14;
    a += (f & 2u) ? 6 : 0;
    b += (f & 2u) ? 6 : 0;
    const F4 s0 = Half4(sa), s1 = Half4(sb), q0 = Half4(ra), q1 = Half4(rb), t0 = Half4(ta), t1 = Half4(tb);
    const F4 scale = REX_VMADDFP(t, simde_mm_sub_ps(s1, s0), s0);
    const F4 near = REX_VMADDFP(t, simde_mm_sub_ps(q1, q0), q0);
    const F4 far = REX_VNMSUBFP(simde_mm_add_ps(q1, q0), t, q0);
    const F4 q = Choose(simde_mm_cmpgt_ps(simde_mm_dp_ps(q0, q1, 0xFF), zero), near, far);
    const F4 d = simde_mm_dp_ps(q, q, 0xFF);
    const F4 e = REX_VRSQRTEFP(d);
    const F4 r = REX_VMADDFP(simde_mm_mul_ps(e, half), REX_VNMSUBFP(d, simde_mm_mul_ps(e, e), one), e);
    const F4 c = simde_mm_mul_ps(sqrt2, simde_mm_mul_ps(q, r));
    const F4 u = simde_mm_mul_ps(c, Pick<1, 2, 0, 0>(c, c));
    const F4 v = simde_mm_mul_ps(Lane<3>(c), Pick<2, 0, 1, 0>(c, c));
    const F4 n = REX_VNMSUBFP(c, c, half);
    const F4 sum = simde_mm_add_ps(u, v), dif = simde_mm_sub_ps(u, v), dia = simde_mm_add_ps(n, Pick<1, 2, 0, 0>(n, n));
    // The rows, by the original's shuffle constants (0x8236F680, 0x82365C40, 0x8236F690) and inserts.
    const F4 r0 = Pick<0, 1, 6, 3>(Pick<1, 4, 0, 1>(dia, sum), dif);
    const F4 r1 = Pick<0, 1, 5, 3>(Pick<0, 6, 0, 0>(dif, dia), sum);
    const F4 r2 = Pick<0, 1, 4, 3>(Pick<2, 5, 0, 0>(sum, dif), dia);
    uint8_t* const o = out + (size_t(uint32_t(ord[2 * i]) << 8 | ord[2 * i + 1]) << 6);
    const F4 pos = REX_VMADDFP(simde_mm_sub_ps(t1, t0), t, t0);
    Store(o, simde_mm_and_ps(simde_mm_mul_ps(r0, Lane<0>(scale)), row_mask));
    Store(o + 16, simde_mm_and_ps(simde_mm_mul_ps(r1, Lane<1>(scale)), row_mask));
    Store(o + 32, simde_mm_and_ps(simde_mm_mul_ps(r2, Lane<2>(scale)), row_mask));
    Store(o + 48, Pick<0, 1, 2, 7>(pos, one));
  }
  {
    // The root's translation: the two samples' own headers.
    alignas(16) float h0[4] = {audio_filter::LoadF(ha), audio_filter::LoadF(ha + 4), audio_filter::LoadF(ha + 8), 0.0f};
    alignas(16) float h1[4] = {audio_filter::LoadF(hb), audio_filter::LoadF(hb + 4), audio_filter::LoadF(hb + 8), 0.0f};
    const F4 v0 = simde_mm_load_ps(h0);
    const F4 v = REX_VMADDFP(simde_mm_sub_ps(simde_mm_load_ps(h1), v0), t, v0);
    Store(out + (size_t(root) << 6) + 48, Pick<0, 1, 2, 7>(v, one));
  }
  const uint8_t* const par = ::banjo::hot::Raw(base, parents);
  for (uint32_t k = 1; k < all; ++k) {
    if (skip != 0u && Load16(base, skip + 2u * k) == 0xFFFFu) continue;
    const uint32_t up = uint32_t(par[2 * k]) << 8 | par[2 * k + 1];
    const uint8_t* const mp = up < all ? out + (size_t(up) << 6) : ::banjo::hot::Raw(base, dst + (up << 6));
    uint8_t* const mc = out + (size_t(k) << 6);
    const F4 p0 = Load(mp), p1 = Load(mp + 16), p2 = Load(mp + 32), p3 = Load(mp + 48);
    F4 row[4] = {Load(mc), Load(mc + 16), Load(mc + 32), Load(mc + 48)};
    for (F4& w : row) {
      F4 v = simde_mm_mul_ps(p0, Lane<0>(w));
      v = REX_VMADDFP(p1, Lane<1>(w), v);
      v = REX_VMADDFP(p2, Lane<2>(w), v);
      w = REX_VMADDFP(p3, Lane<3>(w), v);
    }
    for (int j = 0; j < 4; ++j) Store(mc + 16 * j, row[j]);
  }
  if (ctx.f2.f64 != 1.0) {
    const float g = float(ctx.f2.f64);
    const F4 v = simde_mm_setr_ps(g, g, g, 1.0f);
    for (uint32_t k = 0; k < all; ++k) {
      uint8_t* const o = out + (size_t(k) << 6) + 48;
      Store(o, simde_mm_mul_ps(Load(o), v));
    }
  }
  ctx.r3.s64 = 0;
  return true;
}

}  // namespace n_82AA60E8

// sub_8327DD30 (compressor, mixer, channels, sidechain, -, linked by): 256 samples of each channel.
//   envelope  e = |x| * (1 - a) + a * e + 1e-18                      state +4 + 4 * channel, a at +0
//   curve     e > threshold ? 2^(log2(e / threshold) * ratio) : 1     +68, +72
//   linked    (+92) the channels' curves together: the least, or the greatest (r8 != 0)
//   smoothing g += falling ? attack : release                        state +36 + 4 * channel, the times at +76, +80
//   out = in * g into the mixer's other buffer; the two buffers change places.
namespace n_8327DD30 {

constexpr uint32_t kSamples = 256;

// The generated code's vexptefp.
[[gnu::always_inline]] inline s12::F4 Exp2(s12::F4 x) {
  const simde__m128 n = simde_mm_round_ps(x, SIMDE_MM_FROUND_TO_NEG_INF | SIMDE_MM_FROUND_NO_EXC);
  const simde__m128 f = simde_mm_sub_ps(x, n);
  simde__m128 p = simde_mm_set1_ps(1.8775767e-3f);
  p = REX_VMADDFP(p, f, simde_mm_set1_ps(8.9893397e-3f));
  p = REX_VMADDFP(p, f, simde_mm_set1_ps(5.5826318e-2f));
  p = REX_VMADDFP(p, f, simde_mm_set1_ps(2.4015361e-1f));
  p = REX_VMADDFP(p, f, simde_mm_set1_ps(6.9315308e-1f));
  p = REX_VMADDFP(p, f, simde_mm_set1_ps(1.0f));
  const simde__m128i bits = simde_mm_slli_epi32(simde_mm_add_epi32(simde_mm_cvttps_epi32(n), simde_mm_set1_epi32(127)), 23);
  return simde_mm_mul_ps(p, simde_mm_castsi128_ps(bits));
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace s12;
  if (!On(kAudioFilter)) [[unlikely]] return false;
  const auto L32 = [&](uint32_t a) { return audio_filter::Load32(base, a); };
  const uint32_t self = ctx.r3.u32, mix = ctx.r4.u32, channels = ctx.r5.u32, side = ctx.r6.u32;
  if (channels == 0u || channels > 8u) [[unlikely]] return false;
  if (side != 0u && L32(side) != 0u) return false;
  if (!detail::Straight(self, 96u) || !detail::Straight(mix + 30860u, 8u)) [[unlikely]] return false;
  const uint32_t in_buf = L32(mix + 30860u), out_buf = L32(mix + 30864u);
  const uint32_t in_at = L32(in_buf + 4u), out_at = L32(out_buf + 4u);
  const uint32_t in_step = Load16(base, in_buf + 14u) << 2, out_step = Load16(base, out_buf + 14u) << 2;
  constexpr uint32_t kBytes = kSamples * 4u;
  if (in_step < kBytes || out_step < kBytes || ((in_at | in_step | out_at | out_step) & 15u)) [[unlikely]] return false;
  const uint32_t in_len = in_step * (channels - 1u) + kBytes, out_len = out_step * (channels - 1u) + kBytes;
  if (!detail::Straight(in_at, in_len) || !detail::Straight(out_at, out_len) ||
      audio_filter::Overlap(in_at, in_len, out_at, out_len) || audio_filter::Overlap(self, 96u, out_at, out_len) ||
      audio_filter::Overlap(mix + 30860u, 8u, out_at, out_len))
      [[unlikely]]
    return false;
  uint8_t* const st = ::banjo::hot::Raw(base, self);
  const float alpha = audio_filter::LoadF(st), threshold = audio_filter::LoadF(st + 68), ratio = audio_filter::LoadF(st + 72);
  if (!(threshold > 1e-30f && threshold < 1e30f)) [[unlikely]] return false;
  const bool linked = st[92] != 0, greatest = ctx.r8.s32 != 0;

  for (uint32_t c = 0; c < channels; ++c)
    if (!s.Note(out_at + out_step * c, kBytes)) [[unlikely]] return true;
  if (!s.Note(self + 4u, 64u) || !s.Note(mix + 30860u, 8u)) [[unlikely]] return true;
  s.Hand(kAudioFilter, channels);
  ::banjo::hot::Card(base, self + 4u, 64u);
  ::banjo::hot::Card(base, mix + 30860u, 8u);
  const uint8_t* const in = ::banjo::hot::Raw(base, in_at);
  uint8_t* const out = ::banjo::hot::Raw(base, out_at);

  ctx.fpscr.disableFlushMode();
  uint32_t tiny_bits = 0x219392EFu;
  float tiny;
  std::memcpy(&tiny, &tiny_bits, 4);
  const float inverse = 1.0f / threshold;
  // e^(-2.2 / time), as the original's pow(2.7182817459106445, x).
  const auto decay = [&](uint32_t at) {
    return float(std::pow(2.7182817459106445, double(-2.2f / float(int32_t(L32(self + at))))));
  };
  const float down2 = 1.0f - decay(76u), down1 = down2 - 1.0f, up2 = 1.0f - decay(80u), up1 = up2 - 1.0f;

  // x: four channels' 256 samples, sample i of lane c. Up to four at once; a missing one repeats the last.
  alignas(16) float x[4][kSamples];
  const auto smooth = [&](uint32_t first, uint32_t count) {
    F4 g;
    {
      alignas(16) float t[4];
      for (uint32_t c = 0; c < 4; ++c) t[c] = audio_filter::LoadF(st + 36 + 4 * (first + (c < count ? c : count - 1)));
      g = simde_mm_load_ps(t);
    }
    const F4 d1 = Set(down1), d2 = Set(down2), u1 = Set(up1), u2 = Set(up2), tn = Set(tiny);
    for (uint32_t i = 0; i < kSamples; i += 4) {
      F4 v[4] = {simde_mm_load_ps(x[0] + i), simde_mm_load_ps(x[1] + i), simde_mm_load_ps(x[2] + i), simde_mm_load_ps(x[3] + i)};
      Transpose(v[0], v[1], v[2], v[3]);
      for (F4& w : v) {
        const F4 falling = simde_mm_cmplt_ps(w, g);
        const F4 aim = Fmadds(Choose(falling, d2, u2), w, tn);
        g = Neg(Fmadds(Choose(falling, d1, u1), g, Neg(aim)));
        w = g;
      }
      Transpose(v[0], v[1], v[2], v[3]);
      for (uint32_t c = 0; c < 4; ++c) simde_mm_store_ps(x[c] + i, v[c]);
    }
    alignas(16) float t[4];
    simde_mm_store_ps(t, g);
    for (uint32_t c = 0; c < count; ++c) audio_filter::StoreF(st + 36 + 4 * (first + c), t[c]);
  };
  const auto apply = [&](uint32_t channel, const float* g) {
    ::banjo::hot::Card(base, out_at + out_step * channel, kBytes);
    const uint8_t* p = in + size_t(in_step) * channel;
    uint8_t* d = out + size_t(out_step) * channel;
    for (uint32_t i = 0; i < kSamples; i += 8, p += 32, d += 32) {
      const F4 y0 = simde_mm_mul_ps(Load(p), simde_mm_load_ps(g + i));
      const F4 y1 = simde_mm_mul_ps(Load(p + 16), simde_mm_load_ps(g + i + 4));
      Store(d, y0);
      Store(d + 16, y1);
    }
  };

  alignas(16) float together[kSamples];
  for (uint32_t first = 0; first < channels; first += 4) {
    const uint32_t count = channels - first < 4u ? channels - first : 4u;
    {
      const uint8_t* p[4];
      alignas(16) float t[4];
      for (uint32_t c = 0; c < 4; ++c) {
        const uint32_t ch = first + (c < count ? c : count - 1);
        p[c] = in + size_t(in_step) * ch;
        t[c] = audio_filter::LoadF(st + 4 + 4 * ch);
      }
      F4 e = simde_mm_load_ps(t);
      const F4 keep = Set(alpha), take = Set(1.0f - alpha), tn = Set(tiny), sign = Set(-0.0f);
      for (uint32_t i = 0; i < kSamples; i += 4) {
        F4 v[4] = {Load(p[0] + 4 * i), Load(p[1] + 4 * i), Load(p[2] + 4 * i), Load(p[3] + 4 * i)};
        Transpose(v[0], v[1], v[2], v[3]);
        for (F4& w : v) {
          e = simde_mm_add_ps(Fmadds(simde_mm_andnot_ps(sign, w), take, simde_mm_mul_ps(keep, e)), tn);
          w = e;
        }
        Transpose(v[0], v[1], v[2], v[3]);
        for (uint32_t c = 0; c < 4; ++c) simde_mm_store_ps(x[c] + i, v[c]);
      }
      simde_mm_store_ps(t, e);
      for (uint32_t c = 0; c < count; ++c) audio_filter::StoreF(st + 4 + 4 * (first + c), t[c]);
    }
    ctx.fpscr.enableFlushMode();
    {
      const F4 th = Set(threshold), inv = Set(inverse), one = Set(1.0f), power = Set(ratio);
      for (uint32_t c = 0; c < count; ++c) {
        float* const y = x[c];
        for (uint32_t i = 0; i < kSamples; i += 4) {
          const F4 e = simde_mm_load_ps(y + i);
          const F4 loud = simde_mm_cmpgt_ps(e, th);
          F4 g = one;
          if (simde_mm_movemask_ps(loud) != 0 && ratio != 0.0f) {
            const F4 over = Choose(loud, simde_mm_mul_ps(e, inv), one);
            const F4 by = simde_mm_and_ps(loud, power);
            g = Choose(loud, Exp2(simde_mm_mul_ps(REX_VLOGEFP(over), by)), one);
          }
          simde_mm_store_ps(y + i, g);
        }
        if (linked) {
          if (first + c == 0) {
            std::memcpy(together, y, sizeof(together));
          } else {
            uint32_t* const w = reinterpret_cast<uint32_t*>(together);
            const uint32_t* const n = reinterpret_cast<const uint32_t*>(y);
            for (uint32_t i = 0; i < kSamples; i += 4) {
              const simde__m128i p = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(w + i));
              const simde__m128i q = simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(n + i));
              simde_mm_store_si128(reinterpret_cast<simde__m128i*>(w + i), greatest ? simde_mm_max_epu32(p, q) : simde_mm_min_epu32(p, q));
            }
          }
        }
      }
    }
    if (!linked) {
      ctx.fpscr.disableFlushMode();
      smooth(first, count);
      ctx.fpscr.enableFlushMode();
      for (uint32_t c = 0; c < count; ++c) apply(first + c, x[c]);
    }
    if (first + 4 < channels) ctx.fpscr.disableFlushMode();
  }
  if (linked) {
    // One gain for all: smoothed with the last channel's state.
    for (uint32_t c = 0; c < 4; ++c) std::memcpy(x[c], together, sizeof(together));
    ctx.fpscr.disableFlushMode();
    smooth(channels - 1u, 1u);
    ctx.fpscr.enableFlushMode();
    for (uint32_t c = channels; c-- > 0;) apply(c, x[0]);
  }
  audio_filter::Store32(::banjo::hot::Raw(base, mix + 30860u), out_buf);
  audio_filter::Store32(::banjo::hot::Raw(base, mix + 30864u), in_buf);
  return true;
}

}  // namespace n_8327DD30

// sub_8326E0A0 (transform, x, impulse response 1, 2, sum, f1, f2 = their gains): sum += x * (h1 * g1 + h2 * g2), complex numbers
// (re, im pairs); a response is 16-bit values after a 16-byte head whose first one is the scale. n at +68, 32 floats a turn.
namespace n_8326E0A0 {

template <bool kTwo>
[[gnu::always_inline]] inline void Run(const uint8_t* h, float gh, const uint8_t* k, float gk, const uint8_t* x, uint8_t* y,
                                       uint32_t blocks) {
  using namespace s12;
  const F4 vh = Set(gh), vk = Set(gk);
  const auto shorts = [](const uint8_t* p, F4& lo, F4& hi) {
#if defined(__aarch64__)
    const int16x8_t w = vreinterpretq_s16_u8(vrev16q_u8(vld1q_u8(p)));
    lo = simde__m128_from_neon_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(w))));
    hi = simde__m128_from_neon_f32(vcvtq_f32_s32(vmovl_high_s16(w)));
#else
    alignas(16) float f[8];
    for (int i = 0; i < 8; ++i) f[i] = float(int16_t(uint16_t(p[2 * i]) << 8 | p[2 * i + 1]));
    lo = simde_mm_load_ps(f);
    hi = simde_mm_load_ps(f + 4);
#endif
  };
  for (uint32_t n = 0; n < blocks; ++n) {
    for (int j = 0; j < 4; ++j, h += 16, k += kTwo ? 16 : 0, x += 32, y += 32) {
      F4 a0, a1;
      shorts(h, a0, a1);
      a0 = simde_mm_mul_ps(a0, vh);
      a1 = simde_mm_mul_ps(a1, vh);
      if constexpr (kTwo) {
        F4 b0, b1;
        shorts(k, b0, b1);
        a0 = REX_VMADDFP(b0, vk, a0);
        a1 = REX_VMADDFP(b1, vk, a1);
      }
      const F4 x0 = Load(x), x1 = Load(x + 16);
      const F4 hr = Pick<0, 2, 4, 6>(a0, a1), hi = Pick<1, 3, 5, 7>(a0, a1);
      const F4 xr = Pick<0, 2, 4, 6>(x0, x1), xi = Pick<1, 3, 5, 7>(x0, x1);
      const F4 im = REX_VMADDFP(hr, xi, simde_mm_mul_ps(hi, xr));
      const F4 re = simde_mm_sub_ps(simde_mm_mul_ps(hr, xr), simde_mm_mul_ps(hi, xi));
      Store(y, simde_mm_add_ps(Pick<0, 4, 1, 5>(re, im), Load(y)));
      Store(y + 16, simde_mm_add_ps(Pick<2, 6, 3, 7>(re, im), Load(y + 16)));
    }
  }
}

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kAudioFilter)) [[unlikely]] return false;
  const uint32_t x = ctx.r4.u32, h1 = ctx.r5.u32, h2 = ctx.r6.u32, y = ctx.r7.u32;
  const int32_t n = int32_t(audio_filter::Load32(base, ctx.r3.u32 + 68u));
  if (n < 32 || n > 0x100000 || (audio_filter::Load32(base, 0x83E33520u) & 15u) != 15u) [[unlikely]] return false;  // its tables made
  const uint32_t blocks = uint32_t(n) >> 5, bytes = blocks << 7, small = blocks << 6;
  if (((x | y | h1 | h2) & 15u) || !detail::Straight(x, bytes) || !detail::Straight(y, bytes) ||
      audio_filter::Overlap(x, bytes, y, bytes))
      [[unlikely]]
    return false;
  for (uint32_t h : {h1, h2})
    if (h != 0u && (!detail::Straight(h, small + 16u) || audio_filter::Overlap(h, small + 16u, y, bytes))) [[unlikely]] return false;
  const float f1 = float(ctx.f1.f64), f2 = float(ctx.f2.f64);
  if (f1 != f1 || f2 != f2) [[unlikely]] return false;
  const bool one = h1 != 0u && f1 != 0.0f, two = h2 != 0u && f2 != 0.0f;
  const bool both = one && two && f1 > 0.0f && f2 > 0.0f;
  if (!one && !two) [[unlikely]] return false;  // nothing to do: the original's own way out
  if (!s.Note(y, bytes)) [[unlikely]] return true;
  s.Hand(kAudioFilter, blocks);
  ::banjo::hot::Card(base, y, bytes);
  ctx.fpscr.disableFlushMode();
  const auto gain = [&](uint32_t h, float f) { return f / float(int16_t(s12::Load16(base, h))); };
  const uint8_t* const px = ::banjo::hot::Raw(base, x);
  uint8_t* const py = ::banjo::hot::Raw(base, y);
  const uint8_t* const p1 = ::banjo::hot::Raw(base, h1) + 16;
  const uint8_t* const p2 = ::banjo::hot::Raw(base, h2) + 16;
  if (both) {
    const float g1 = gain(h1, f1), g2 = gain(h2, f2);
    ctx.fpscr.enableFlushMode();
    Run<true>(p1, g1, p2, g2, px, py, blocks);
    return true;
  }
  if (one) {
    const float g = gain(h1, f1);
    ctx.fpscr.enableFlushMode();
    Run<false>(p1, g, p1, g, px, py, blocks);
  }
  if (two) {
    ctx.fpscr.disableFlushMode();
    const float g = gain(h2, f2);
    ctx.fpscr.enableFlushMode();
    Run<false>(p2, g, p2, g, px, py, blocks);
  }
  return true;
}

}  // namespace n_8326E0A0

// sub_832734D0 (sum, x, -, -, samples, f1 = gain, f2 = its step): sum += x * gain, the gain rising for 64 samples.
// sub_83273378 (sum, x, -, samples, f1 = gain): the same with one gain.
namespace mix_add {

[[gnu::always_inline]] inline void Block(uint8_t* d, const uint8_t* p, const s12::F4 (&g)[8]) {
  s12::F4 v[8];
  for (int k = 0; k < 8; ++k) v[k] = REX_VMADDFP(g[k], s12::Load(p + 16 * k), s12::Load(d + 16 * k));
  for (int k = 0; k < 8; ++k) s12::Store(d + 16 * k, v[k]);
}
[[gnu::always_inline]] inline void Rest(uint8_t* d, const uint8_t* p, float gain, uint32_t blocks) {
  const s12::F4 v = s12::Set(gain);
  const s12::F4 g[8] = {v, v, v, v, v, v, v, v};
  for (uint32_t b = 0; b < blocks; ++b, d += 128, p += 128) {
    __builtin_prefetch(p + 256);
    __builtin_prefetch(p + 320);
    __builtin_prefetch(d + 256);
    __builtin_prefetch(d + 320);
    Block(d, p, g);
  }
}
[[gnu::always_inline]] inline bool Ready(uint32_t d, uint32_t p, uint32_t bytes) {
  return ((d | p) & 15u) == 0u && detail::Straight(d, bytes) && detail::Straight(p, bytes) && !audio_filter::Overlap(d, bytes, p, bytes);
}

}  // namespace mix_add

namespace n_832734D0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace s12;
  if (!On(kXAudioMix)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, bytes = (ctx.r7.u32 << 2) & ~15u;
  if (ctx.r7.u32 < 96u || ctx.r7.u32 > 0x10000u || (bytes & 127u) || !mix_add::Ready(dst, src, bytes)) [[unlikely]] return false;
  if (!s.Note(dst, bytes)) [[unlikely]] return true;
  s.Hand(kXAudioMix, ctx.r7.u32);
  ::banjo::hot::Card(base, dst, bytes);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  const uint8_t* p = ::banjo::hot::Raw(base, src);
  ctx.fpscr.disableFlushMode();
  const double f1 = ctx.f1.f64, f2 = ctx.f2.f64;
  const F4 step = Set(float(f2 * 4.0));
  const float last = float(REX_FMADDS(f2, 64.0, f1));
  F4 g = simde_mm_setr_ps(float(f1), float(f1 + f2), float(REX_FMADDS(f2, 2.0, f1)), float(REX_FMADDS(f2, 3.0, f1)));
  ctx.fpscr.enableFlushMode();
  for (int b = 0; b < 2; ++b, d += 128, p += 128) {
    const F4 v[8] = {g,
                     REX_VMADDFP(Set(1.0f), step, g),
                     REX_VMADDFP(Set(2.0f), step, g),
                     REX_VMADDFP(Set(3.0f), step, g),
                     REX_VMADDFP(Set(4.0f), step, g),
                     REX_VMADDFP(Set(5.0f), step, g),
                     REX_VMADDFP(Set(6.0f), step, g),
                     REX_VMADDFP(Set(7.0f), step, g)};
    g = REX_VMADDFP(Set(8.0f), step, g);
    __builtin_prefetch(p + 256);
    __builtin_prefetch(p + 320);
    __builtin_prefetch(d + 256);
    __builtin_prefetch(d + 320);
    mix_add::Block(d, p, v);
  }
  mix_add::Rest(d, p, last, (bytes >> 7) - 2u);
  return true;
}
}  // namespace n_832734D0

namespace n_83273378 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kXAudioMix)) [[unlikely]] return false;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, count = ctx.r6.u32, bytes = count << 2;
  if (((dst | src) & 127u) || (count & 63u) || count == 0u || count > 0x10000u || !mix_add::Ready(dst, src, bytes)) [[unlikely]]
    return false;
  if (!s.Note(dst, bytes)) [[unlikely]] return true;
  s.Hand(kXAudioMix, count);
  ::banjo::hot::Card(base, dst, bytes);
  ctx.fpscr.enableFlushMode();
  mix_add::Rest(::banjo::hot::Raw(base, dst), ::banjo::hot::Raw(base, src), float(ctx.f1.f64), bytes >> 7);
  return true;
}
}  // namespace n_83273378

// sub_83272C30 (samples, x, out, &position, &fraction (its high half), step 16.16): out = x[i] + (x[i + 1] - x[i]) * fraction.
namespace n_83272C30 {

template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  using namespace s12;
  if (!On(kAudioFilter)) [[unlikely]] return false;
  const uint32_t count = ctx.r3.u32, src = ctx.r4.u32, dst = ctx.r5.u32, at = ctx.r6.u32, part = ctx.r7.u32, step = ctx.r8.u32;
  if (count == 0u || count > 0x1000u || step > 0x100000u) [[unlikely]] return false;
  uint32_t pos = audio_filter::Load32(base, at), frac = Load16(base, part);
  const uint64_t span = ((uint64_t(frac) + uint64_t(step) * count) >> 16) + 2u;
  if (pos > 0x1000000u || !detail::Straight(src, uint32_t(pos + span) * 4u) || !detail::Straight(dst, count * 4u) ||
      !detail::Straight(at, 4u) || !detail::Straight(part, 4u) || audio_filter::Overlap(dst, count * 4u, src + pos * 4u, uint32_t(span) * 4u) ||
      audio_filter::Overlap(dst, count * 4u, at, 4u) || audio_filter::Overlap(dst, count * 4u, part, 4u))
      [[unlikely]]
    return false;
  if (!s.Note(dst, count * 4u) || !s.Note(at, 4u) || !s.Note(part, 4u)) [[unlikely]] return true;
  s.Hand(kAudioFilter, count);
  ::banjo::hot::Card(base, dst, count * 4u);
  ::banjo::hot::Card(base, at, 4u);
  ::banjo::hot::Card(base, part, 4u);
  ctx.fpscr.disableFlushMode();
  const uint8_t* const x = ::banjo::hot::Raw(base, src);
  uint8_t* d = ::banjo::hot::Raw(base, dst);
  uint32_t left = count;
  const float unit = audio_filter::LoadF(::banjo::hot::Raw(base, 0x823F4FA4u));  // 1.5258e-05: the game's own, not 1 / 65536
#if defined(__aarch64__)
  const uint32x4_t low = vdupq_n_u32(0xFFFFu);
  const uint32_t ramp[4] = {0u, step, step * 2u, step * 3u};
  const uint32x4_t first = vld1q_u32(ramp);
  for (; left >= 4u; left -= 4u, d += 16) {
    const uint8_t* const p = x + size_t(pos) * 4u;
    const uint32_t a1 = frac + step, a2 = a1 + step, a3 = a2 + step, a4 = a3 + step;
    const float32x4_t v0 = vreinterpretq_f32_u8(vrev32q_u8(vcombine_u8(vld1_u8(p), vld1_u8(p + size_t(a1 >> 16) * 4u))));
    const float32x4_t v1 =
        vreinterpretq_f32_u8(vrev32q_u8(vcombine_u8(vld1_u8(p + size_t(a2 >> 16) * 4u), vld1_u8(p + size_t(a3 >> 16) * 4u))));
    const float32x4_t f = vmulq_n_f32(vcvtq_f32_u32(vandq_u32(vaddq_u32(vdupq_n_u32(frac), first), low)), unit);
    const float32x4_t y0 = vuzp1q_f32(v0, v1), y1 = vuzp2q_f32(v0, v1);
    vst1q_u8(d, vrev32q_u8(vreinterpretq_u8_f32(vfmaq_f32(y0, vsubq_f32(y1, y0), f))));
    pos += a4 >> 16;
    frac = a4 & 0xFFFFu;
  }
#endif
  for (; left != 0u; --left, d += 4) {
    const uint8_t* const p = x + size_t(pos) * 4u;
    const float y0 = audio_filter::LoadF(p), y1 = audio_filter::LoadF(p + 4);
    const float f = float(frac) * unit;
    audio_filter::StoreF(d, float(REX_FMADDS(double(float(y1 - y0)), double(f), double(y0))));
    frac += step;
    pos += frac >> 16;
    frac &= 0xFFFFu;
  }
  audio_filter::Store32(::banjo::hot::Raw(base, at), pos);
  audio_filter::Store32(::banjo::hot::Raw(base, part), frac << 16);
  return true;
}

}  // namespace n_83272C30
}  // namespace banjo::hand
#endif

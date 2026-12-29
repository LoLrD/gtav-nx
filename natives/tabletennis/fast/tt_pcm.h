// tabletennis-nx (2026-12-29): XAudio's 16-bit PCM source, where every decoded sound is resampled and given its volume.
// n_824801B8 is the mono one, n_82480298 the stereo one.
//
// A source's state (r3), as far as it is used here:
//    0 the samples   4 frames in them   8 the frame it stands at   13 (byte) channels a frame   20 where to write
//   24 samples to write   28 samples written   36 the volume   40 the volume to reach by the end   44 source frames a sample
//   48 the fraction of a frame   52, 56 the last frame of the buffer before (left, right)
// A sample is the straight line between two frames, x + (y - x) * fraction, times the volume. The right channel is written
// 1,024 bytes behind the left one.
//
// The game has two loops for each: a quick one (samples in eights, enough frames left) and a general one for everything else:
// the ends of a buffer, and a buffer exactly as long as what is asked for, which is each of the game's own mixes. They round
// differently: `kGeneral`. The general one takes one sample at a time, 71 cycles each in stereo.
//
// Here:
// - Both take eight samples a pass. How many can be made before the frames run out is one comparison, not a test a sample.
// - Up to one frame a sample, the frames of eight samples lie within nine: two loads side by side and a table lookup in each.
//   Which frame a sample takes: a number that is the same in every pass, and one more where its fraction's sum ran over.
// - Above that, a frame and the one behind it are one load (4 bytes mono, 8 stereo). The game loads each number for itself.
// - What is left over at the end of a run of 8 or more: the last eight once more, from the same frames to the same places.
// - One frame a sample and no fraction (the mixes): the samples lie side by side, and the line is its first point.
// - The volume moves in few calls: while it stands still it is one number.
//
// Left to the copy: more than 256 samples, no channel, samples written over what is read, and in the general loop a position whose
// last bit is set (source() says why; no sound has one).
//
// Cortex-A57 (llvm-mca over recorded calls), a call of 256 samples. Mono: quick 2,099 cycles against 926 (44 %), general 6,052
// against 682 (11 %). Stereo: quick 4,274 against 1,502 (35 %), general 18,030 against 2,004 (11 %), a mix at one frame a
// sample 18,150 against 712 (4 %), a single last sample 196 against 88.
#pragma once

namespace tt::native::pcm {

constexpr uint32_t kMost = 256;       // the samples of one XAudio frame
constexpr uint32_t kRight = 4 * kMost;  // the right channel's place behind the left one

#if defined(__aarch64__)
using Shorts = int16x8_t;
using Words = uint32x4_t;
TT_INLINE f4 wrap(float32x4_t v) { return simde__m128_from_neon_f32(v); }
// Samples 0-3 and 4-7 as floats (x / 32768), and the differences y - x (exact: 17 bits).
TT_INLINE f4 low(Shorts x) { return wrap(vcvtq_n_f32_s32(vmovl_s16(vget_low_s16(x)), 15)); }
TT_INLINE f4 high(Shorts x) { return wrap(vcvtq_n_f32_s32(vmovl_high_s16(x), 15)); }
TT_INLINE f4 low(Shorts y, Shorts x) { return wrap(vcvtq_n_f32_s32(vsubl_s16(vget_low_s16(y), vget_low_s16(x)), 15)); }
TT_INLINE f4 high(Shorts y, Shorts x) { return wrap(vcvtq_n_f32_s32(vsubl_high_s16(y, x), 15)); }
TT_INLINE Words words(uint32_t first, uint32_t step) { return vmlaq_n_u32(vdupq_n_u32(first), Words{0, 1, 2, 3}, step); }
TT_INLINE Words plus(Words a, uint32_t b) { return vaddq_u32(a, vdupq_n_u32(b)); }
// The fraction a position's low word stands for, without its last bit, as the game has it.
TT_INLINE f4 fraction(Words p) { return wrap(vcvtq_n_f32_u32(vshrq_n_u32(p, 1), 31)); }

template <class T>
TT_INLINE T raw(const uint8_t* p) {
  T v;
  std::memcpy(&v, p, sizeof(v));
  return v;
}
TT_INLINE float32x4_t zip(float a, float b) {  // by name: GCC would clear the upper lanes first
  float32x4_t r;
  __asm__("zip1 %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
TT_INLINE float32x4_t pair(double a, double b) {
  float32x4_t r;
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(r) : "w"(a), "w"(b));
  return r;
}
TT_INLINE Shorts order(float32x4_t v) { return vreinterpretq_s16_u8(vrev16q_u8(vreinterpretq_u8_f32(v))); }

// Eight frames x and those behind them, y: frame k is the whole part of P + k * step.
TT_INLINE void gather(const uint8_t* src, uint64_t P, uint64_t step, Shorts (&x)[1], Shorts (&y)[1]) {
  const auto next = [&] {
    const float v = raw<float>(src + (P >> 32) * 2);
    P += step;
    return v;
  };
  const float a = next(), b = next(), c = next(), d = next(), e = next(), f = next(), g = next(), h = next();
  const Shorts p = order(lows2(zip(a, b), zip(c, d))), q = order(lows2(zip(e, f), zip(g, h)));
  x[0] = vuzp1q_s16(p, q), y[0] = vuzp2q_s16(p, q);
}
TT_INLINE void gather(const uint8_t* src, uint64_t P, uint64_t step, Shorts (&x)[2], Shorts (&y)[2]) {
  const auto next = [&] {
    const double v = raw<double>(src + (P >> 32) * 4);
    P += step;
    return v;
  };
  const double a = next(), b = next(), c = next(), d = next(), e = next(), f = next(), g = next(), h = next();
  const int32x4_t p = vreinterpretq_s32_s16(order(pair(a, b))), q = vreinterpretq_s32_s16(order(pair(c, d)));
  const int32x4_t r = vreinterpretq_s32_s16(order(pair(e, f))), s = vreinterpretq_s32_s16(order(pair(g, h)));
  const Shorts x0 = vreinterpretq_s16_s32(vuzp1q_s32(p, q)), x1 = vreinterpretq_s16_s32(vuzp1q_s32(r, s));
  const Shorts y0 = vreinterpretq_s16_s32(vuzp2q_s32(p, q)), y1 = vreinterpretq_s16_s32(vuzp2q_s32(r, s));
  x[0] = vuzp1q_s16(x0, x1), x[1] = vuzp2q_s16(x0, x1);
  y[0] = vuzp1q_s16(y0, y1), y[1] = vuzp2q_s16(y0, y1);
}
// The same from nine frames side by side at p, for a step of one frame at most. f0, f1: the eight positions' low words.
struct Near {
  Words low0, low1;  // k * step, the low words
  uint16x8_t bytes;  // and the whole parts, as the two bytes of that number (the guest's order reversed)
};
TT_INLINE Near near_frames(uint64_t step) {
  alignas(16) uint16_t b[8];
  for (uint32_t k = 0; k < 8; ++k) b[k] = uint16_t(uint32_t(k * step >> 32) * 0x202 + 1);
  return {words(0, uint32_t(step)), words(4 * uint32_t(step), uint32_t(step)), vld1q_u16(b)};
}
TT_INLINE uint8x16_t places(const Near& n, Words f0, Words f1) {
  const uint16x8_t over = vmovn_high_u32(vmovn_u32(vcltq_u32(f0, n.low0)), vcltq_u32(f1, n.low1));
  return vreinterpretq_u8_u16(vaddq_u16(n.bytes, vandq_u16(over, vdupq_n_u16(0x202))));
}
TT_INLINE void pick(const uint8_t* p, const Near& n, Words f0, Words f1, Shorts (&x)[1], Shorts (&y)[1]) {
  const uint8x16_t t = places(n, f0, f1);
  x[0] = vreinterpretq_s16_u8(vqtbl1q_u8(vld1q_u8(p), t)), y[0] = vreinterpretq_s16_u8(vqtbl1q_u8(vld1q_u8(p + 2), t));
}
TT_INLINE void pick(const uint8_t* p, const Near& n, Words f0, Words f1, Shorts (&x)[2], Shorts (&y)[2]) {
  const uint8x16_t t = places(n, f0, f1);
  const uint16x8x2_t a = vld2q_u16(reinterpret_cast<const uint16_t*>(p)), b = vld2q_u16(reinterpret_cast<const uint16_t*>(p + 4));
  for (int c = 0; c < 2; ++c) {
    x[c] = vreinterpretq_s16_u8(vqtbl1q_u8(vreinterpretq_u8_u16(a.val[c]), t));
    y[c] = vreinterpretq_s16_u8(vqtbl1q_u8(vreinterpretq_u8_u16(b.val[c]), t));
  }
}
// Eight frames side by side.
TT_INLINE void take(const uint8_t* p, Shorts (&x)[1]) { x[0] = vreinterpretq_s16_u8(vrev16q_u8(vld1q_u8(p))); }
TT_INLINE void take(const uint8_t* p, Shorts (&x)[2]) {
  const int16x8x2_t v = vld2q_s16(reinterpret_cast<const int16_t*>(p));
  x[0] = vreinterpretq_s16_u8(vrev16q_u8(vreinterpretq_u8_s16(v.val[0])));
  x[1] = vreinterpretq_s16_u8(vrev16q_u8(vreinterpretq_u8_s16(v.val[1])));
}
#else
struct Shorts {
  int16_t v[8];
};
using Words = i4;
TT_INLINE f4 scaled(int32_t a, int32_t b, int32_t c, int32_t d) {
  return mul(simde_mm_cvtepi32_ps(simde_mm_setr_epi32(a, b, c, d)), splat(1.0f / 32768.0f));
}
TT_INLINE f4 low(const Shorts& x) { return scaled(x.v[0], x.v[1], x.v[2], x.v[3]); }
TT_INLINE f4 high(const Shorts& x) { return scaled(x.v[4], x.v[5], x.v[6], x.v[7]); }
TT_INLINE f4 low(const Shorts& y, const Shorts& x) { return scaled(y.v[0] - x.v[0], y.v[1] - x.v[1], y.v[2] - x.v[2], y.v[3] - x.v[3]); }
TT_INLINE f4 high(const Shorts& y, const Shorts& x) { return scaled(y.v[4] - x.v[4], y.v[5] - x.v[5], y.v[6] - x.v[6], y.v[7] - x.v[7]); }
TT_INLINE Words words(uint32_t first, uint32_t step) {
  return simde_mm_setr_epi32(int32_t(first), int32_t(first + step), int32_t(first + 2 * step), int32_t(first + 3 * step));
}
TT_INLINE Words plus(Words a, uint32_t b) { return simde_mm_add_epi32(a, simde_mm_set1_epi32(int32_t(b))); }
TT_INLINE f4 fraction(Words p) { return mul(simde_mm_cvtepi32_ps(simde_mm_srli_epi32(p, 1)), splat(0x1p-31f)); }
template <int C>
TT_INLINE void gather(const uint8_t* src, uint64_t P, uint64_t step, Shorts (&x)[C], Shorts (&y)[C]) {
  for (int k = 0; k < 8; ++k, P += step)
    for (int c = 0; c < C; ++c) {
      const uint8_t* const p = src + (P >> 32) * 2 * C + 2 * c;
      x[c].v[k] = int16_t(ld16(p)), y[c].v[k] = int16_t(ld16(p + 2 * C));
    }
}
struct Near {};
TT_INLINE Near near_frames(uint64_t) { return {}; }
template <int C>
TT_INLINE void pick(const uint8_t*, const Near&, Words, Words, Shorts (&)[C], Shorts (&)[C]) {}  // (not asked for: below)
template <int C>
TT_INLINE void take(const uint8_t* p, Shorts (&x)[C]) {
  for (int k = 0; k < 8; ++k)
    for (int c = 0; c < C; ++c) x[c].v[k] = int16_t(ld16(p + 2 * (C * k + c)));
}
#endif

struct Run {
  const uint8_t* from;  // frame 0
  uint8_t* to;
  uint64_t P, step;  // 32.32
  uint32_t frames;
  const float* volumes;  // one a sample, or null: they are all `volume`
  float volume;
};

// x + (y - x) * f, times g. The quick loop: x * g + (y - x) * (f * g), the sum with one rounding. The general one: the dot
// product (x * g) + (y * (f * g) - x * (f * g)), each product rounded.
template <bool kGeneral, bool kSecond>
TT_INLINE f4 line(const Shorts& x, const Shorts& y, f4 fg, f4 g) {
  const f4 a = kSecond ? high(x) : low(x);
  if constexpr (kGeneral) {
    const f4 b = kSecond ? high(y) : low(y);
    return add(mul(a, g), sub(mul(b, fg), mul(a, fg)));
  } else {
    return madd(kSecond ? high(y, x) : low(y, x), fg, mul(a, g));
  }
}

// One sample between the frames x and y (as floats).
TT_INLINE float one(float x, float y, uint32_t low, float g) {
  const float fg = float(int32_t(low >> 1)) * 0x1p-31f * g;
  const float b = y * fg, a = x * fg;
  return x * g + (b - a);
}
TT_INLINE float sample(const uint8_t* p) { return float(int32_t(int16_t(ld16(p)))) * 0x1p-15f; }

template <int C, bool kGeneral, bool kMoves>
void run(const Run& r, uint32_t first, uint32_t end) {
  const uint8_t* const from = r.from;
  uint8_t* const out = r.to;
  const uint64_t step = r.step;
  const uint32_t low = uint32_t(step), frames = r.frames;
  const f4 still = splat(r.volume);
#if defined(__aarch64__)
  const bool slow = step <= uint64_t(1) << 32;
#else
  constexpr bool slow = false;
#endif
  const Near n = near_frames(step);
  const auto eight = [&](uint32_t k, uint64_t P, Words f0, Words f1) __attribute__((always_inline)) {
    Shorts x[C], y[C];
    if (slow && uint32_t(P >> 32) + 9 <= frames) [[likely]] pick(from + (P >> 32) * 2 * C, n, f0, f1, x, y);
    else gather(from, P, step, x, y);
    const f4 g0 = kMoves ? ldraw(reinterpret_cast<const uint8_t*>(r.volumes + k)) : still;
    const f4 g1 = kMoves ? ldraw(reinterpret_cast<const uint8_t*>(r.volumes + k + 4)) : still;
    const f4 fg0 = mul(fraction(f0), g0), fg1 = mul(fraction(f1), g1);
    for (int c = 0; c < C; ++c) {
      uint8_t* const to = out + 4 * k + kRight * c;
      st(to, line<kGeneral, false>(x[c], y[c], fg0, g0));
      st(to + 16, line<kGeneral, true>(x[c], y[c], fg1, g1));
    }
  };
  uint32_t k = first;
  uint64_t P = r.P + first * step;
  Words f0 = words(uint32_t(P), low), f1 = plus(f0, 4 * low);
  for (; k + 8 <= end; k += 8, P += 8 * step) {
    eight(k, P, f0, f1);
    f0 = plus(f0, 8 * low), f1 = plus(f1, 8 * low);
  }
  if (k == end) return;
  if (end - first >= 8) {
    k = end - 8, P = r.P + k * step;
    f0 = words(uint32_t(P), low);
    return eight(k, P, f0, plus(f0, 4 * low));
  }
  for (; k < end; ++k, P += step)  // (only the general loop gets here)
    for (int c = 0; c < C; ++c) {
      const uint8_t* const p = from + (P >> 32) * 2 * C + 2 * c;
      stf(out + 4 * k + kRight * c, one(sample(p), sample(p + 2 * C), uint32_t(P), kMoves ? r.volumes[k] : r.volume));
    }
}

// One frame a sample, no fraction, a volume above zero that stands still.
template <int C>
TT_INLINE void scale(const uint8_t* from, uint8_t* to, uint32_t n, float volume) {
  const f4 g = splat(volume);
  const auto eight = [&](uint32_t k) {
    Shorts x[C];
    take(from + 2 * C * k, x);
    for (int c = 0; c < C; ++c) {
      st(to + 4 * k + kRight * c, mul(low(x[c]), g));
      st(to + 4 * k + kRight * c + 16, mul(high(x[c]), g));
    }
  };
  for (uint32_t k = 0; k + 8 <= n; k += 8) eight(k);
  if (n & 7) eight(n - 8);
}

template <int C>
TT_INLINE bool source(PPCContext& ctx, uint8_t* base) {
  const uint32_t state = ctx.r3.u32;
  uint8_t* const s = at(base, state);
  const uint32_t pcm = ld32(s), frames = ld32(s + 4), channels = s[13], wanted = ld32(s + 24), written = ld32(s + 28);
  const uint32_t n = wanted - written, out0 = ld32(s + 20), out = out0 + 4 * written;
  const uint32_t in = pcm + 2 * channels * ld32(s + 8);
  const int32_t left = int32_t(frames - ld32(s + 8));  // frames from here on
  const float volume = ldf(s + 36), target = ldf(s + 40), step = ldf(s + 44), frac = ldf(s + 48);
  // XAudio asks for 256 samples or what a buffer's end left of them. Anything else runs the copy.
  if (n - 1u >= kMost || channels == 0 || uint32_t(left) > 0x1000000u || !(step >= 0.0f && step < 64.0f) || !(frac > -64.0f && frac < 0x1p20f)) [[unlikely]]
    return false;
  const uint32_t reach = 2 * C * uint32_t(left), bytes = 4 * n + (C == 2 ? kRight : 0);
  if (out - in < reach || in - out < bytes) [[unlikely]] return false;  // it would write over its own samples

  const uint64_t P = uint64_t(int64_t(double(frac) * 0x1p32)), D = uint64_t(double(step) * 0x1p32);
  const bool general = ((n & 7) | (out & 15)) != 0 || frac < 0.0f || float(left - 1) <= __builtin_fmaf(step, float(n), frac);
  // The general loop halves the position with a shift of the whole vector: an odd one's last bit runs into the next word and
  // makes the fraction one too large. No step a sound has makes an odd position (floats, times 2^32). The copy has it.
  if (general && ((P | D) & 1)) [[unlikely]] return false;
  ctx.fpscr.enableFlushMode();
  uint8_t* const to = at(base, out);
  Run r = {at(base, in), to, P, D, uint32_t(left), nullptr, volume};
  float volumes[kMost + 8];
  const float change = general ? (target - volume) * get<0>(rcp(splat(float(int32_t(n))))) : (target - volume) / float(int32_t(n));
  float last = target;
  if (change != 0.0f) [[unlikely]] {  // (or not a number)
    r.volumes = volumes;
    if (general) {
      float g = volume;
      for (uint32_t k = 0; k < n; ++k) volumes[k] = g, g += change;
      volumes[n] = g;
    } else {
      f4 g0 = add(splat(volume), mul(splat(change), make(0, 1, 2, 3))), g1 = add(splat(volume), mul(splat(change), make(4, 5, 6, 7)));
      const f4 more = splat(change * 8.0f);
      for (uint32_t k = 0; k < n; k += 8, g0 = add(g0, more), g1 = add(g1, more))
        straw(reinterpret_cast<uint8_t*>(volumes + k), g0), straw(reinterpret_cast<uint8_t*>(volumes + k + 4), g1);
    }
  }

  uint32_t k = 0;
  uint64_t end = P + n * D;
  uint32_t frame = uint32_t(end >> 32);  // where the next call goes on
  if (!general) {
    if (r.volumes) run<C, false, true>(r, 0, n);
    else run<C, false, false>(r, 0, n);
    k = n;
  } else {
    // Before the first frame: between it and the last one of the buffer before.
    uint64_t at_ = P;
    for (; int64_t(at_) < 0 && k < n; ++k, at_ += D)
      for (int c = 0; c < C; ++c)
        stf(to + 4 * k + kRight * c, one(ldf(s + 52 + 4 * c), sample(r.from + 2 * c), uint32_t(at_), r.volumes ? volumes[k] : volume));
    // As many as have a frame behind theirs.
    const int64_t stop = int64_t(left - 1) * (int64_t(1) << 32);
    uint32_t m = n;
    if (k < n && int64_t(at_ + (n - 1 - k) * D) >= stop) m = k + (int64_t(at_) >= stop ? 0u : uint32_t((uint64_t(stop) - at_ + D - 1) / D));
    if (k < m) {
      if (D == uint64_t(1) << 32 && uint32_t(at_) == 0 && !r.volumes && volume > 0.0f && m - k >= 8)
        scale<C>(r.from + 2 * C * (at_ >> 32), to + 4 * k, m - k, volume);
      else if (r.volumes) run<C, true, true>(r, k, m);
      else run<C, true, false>(r, k, m);
      at_ += (m - k) * D, k = m;
    }
    int64_t i = int64_t(at_) >> 32;
    i += i < 0;
    if (k < n) {  // the frames ran out
      if (i == left - 1) {
        for (int c = 0; c < C; ++c) stf(s + 52 + 4 * c, sample(r.from + 2 * C * i + 2 * c));
        ++i;
      } else if (i > left) {
        at_ += uint64_t(i - left) << 32;
      }
    }
    frame = uint32_t(i), end = at_ - (uint64_t(i) << 32);
    last = r.volumes ? volumes[k] : volume;
  }
  card(base, out, 4 * k);
  if constexpr (C == 2) card(base, out + kRight, 4 * k);
  card(base, state, 60);

  ctx.fpscr.disableFlushMode();
  stf(s + 36, last);
  const uint32_t here = (in + 2 * C * frame - pcm) / (2 * channels);
  st32(s + 8, here < frames ? here : frames);
  st32(s + 28, written + k < wanted ? written + k : wanted);
  stf(s + 48, float((general ? double(int64_t(end)) : double(uint32_t(end))) * 0x1p-32));
  return true;
}

}  // namespace tt::native::pcm

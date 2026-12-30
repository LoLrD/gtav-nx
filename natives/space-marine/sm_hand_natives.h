// From spacemarine-nx (github.com/BanhMi93P/spacemarine-nx at d093b6ba5, GPL-3.0), app/src/cpu/hot/sm_hand_natives.h.
// Reference code of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Warhammer 40,000:
// Space Marine (title 5451082C), XDK 2.0.20500. New here: the curve lookup 8291FBD0 (exact = f1), the Vec3 clamp
// 82935B68, and two loops of Wwise: the biquad 82CCD558 and the channel mix with a constant or ramped gain 82CD2968
// (another Wwise game may have the same code). The rest are the base's natives at this XDK's addresses. The port shows
// no comparison with the originals for its four, so run the guard before you trust them; on this PC the mix's NEON and
// plain forms gave the same bytes over 20,000 random calls, and the curve lookup what a plain search gives.
#pragma once

// spacemarine-nx: verified hand-written ARM64 NEON / C++ native replacements for
//   1. 12 XDK 2.0.20500 CRT & Direct3D ChunkCopy SDK routines (exact instruction matches
//      from renut_nx_ultimate_base's Bangai-O, Blur, Katamari, PGR3, and PGR4 native libraries),
//   2. 4 top Switch console-profiled Space Marine pure-leaf routines (86 ARM samples total):
//        - 8291FBD0 (39 samples): sorted float-key LUT binary search + linear interpolation
//        - 82CD2968 (18 samples): Wwise audio channel constant/ramped gain mix
//        - 82935B68 (16 samples): Vec3 epsilon (< 1e-6f) clamp to 0.0f
//        - 82CCD558 (13 samples): Wwise 2nd-order IIR biquad audio filter
// Included inside namespace banjo::hand from app/src/cpu/hot/banjo_hand_natives.h.

#include <bit>
#include <type_traits>

namespace sm_hand {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;

[[gnu::always_inline]] inline u8 R8(u8* base, u32 a) { return *::banjo::hot::Raw(base, a); }
[[gnu::always_inline]] inline u32 R16(u8* base, u32 a) {
  u16 v;
  std::memcpy(&v, ::banjo::hot::Raw(base, a), 2);
  return __builtin_bswap16(v);
}
[[gnu::always_inline]] inline bool Overlap(u32 a, u64 an, u32 b, u64 bn) {
  return u64(a) < u64(b) + bn && u64(b) < u64(a) + an;
}
[[gnu::always_inline]] inline bool Straight64(u32 a, u64 n) {
  if (u64(a) + n > 0x100000000ull) return false;
  return ::banjo::hot::PhysOff(a) == ::banjo::hot::PhysOff(u32(a + n - 1u));
}

template <bool ZL, bool SRC16, class S>
[[gnu::always_inline]] inline bool ChunkCopy(PPCContext& __restrict ctx, u8* base, S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const u32 dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32;
  if (n == 0 || (n & 127u) || n > (1u << 24) || (dst & (ZL ? 127u : 15u))) [[unlikely]] return false;
  const u32 s0 = SRC16 ? (src & ~15u) : src;
  if (!Straight64(dst, n) || !Straight64(s0, u64(n) + 16u) || Overlap(dst, n, s0, u64(n) + 16u)) [[unlikely]]
    return false;
  if (!s.Note(dst, n)) [[unlikely]] return true;
  std::memcpy(::banjo::hot::Raw(base, dst), ::banjo::hot::Raw(base, s0), n);
  ::banjo::hot::Card(base, dst, n);
  return true;
}

}  // namespace sm_hand

// ---------------------------------------------------------------------------------------------------------------------
// XDK 2.0.20500 C Runtime & Direct3D ChunkCopy natives (guarded by banjo_hand_sm_sdk)

// sub_8295BB80 - XDK C runtime memmove (exact match to Bangai-O n_82424250; exact=r3).
namespace n_8295BB80 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  if (!On(kSmSdk) || !On(kMemcpy)) [[unlikely]] return false;
  const int32_t dst = ctx.r3.s32, src = ctx.r4.s32;
  if (dst == src) return true;
  if (dst > src) return false;
  return n_82C111C0::Native(ctx, base, s);
}
}  // namespace n_8295BB80

// sub_8295BAD8 - XDK C runtime word-aligned forward memcpy (exact match to Blur n_82954218; exact=r4..r10).
namespace n_8295BAD8 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint64_t d64 = ctx.r3.u64, s64 = ctx.r4.u64, n64 = ctx.r5.u64;
  if (n64 >= 0x80000000ull) [[unlikely]] return false;
  const uint32_t d = uint32_t(d64), src = uint32_t(s64), n = uint32_t(n64);
  if (n != 0) {
    if (!detail::Straight(d, n) || !detail::Straight(src, n)) [[unlikely]] return false;
    if (uint32_t(d - src) - 1u < n - 1u) [[unlikely]] return false;
  }
  const uint32_t mis = d & 3u;
  const uint32_t head = mis ? (n < 4u - mis ? n : 4u - mis) : 0u;
  const uint32_t words = (n - head) >> 2;
  s.Hand(kSmSdk, n);
  uint32_t last = 0;
  if (words != 0) {
    const uint8_t* q = ::banjo::hot::Raw(base, src + head + 4u * (words - 1u));
    last = uint32_t(q[0]) << 24 | uint32_t(q[1]) << 16 | uint32_t(q[2]) << 8 | uint32_t(q[3]);
  }
  if (n != 0) {
    if (!s.Note(d, n)) [[unlikely]] return true;
    ::banjo::hot::Card(base, d, n);
    uint8_t* dp = ::banjo::hot::Raw(base, d);
    const uint8_t* sp = ::banjo::hot::Raw(base, src);
    if (n <= 64u)
      detail::CopySmall(dp, sp, n);
    else if (n <= 128u)
      detail::CopyMedium(dp, sp, n);
    else
      std::memmove(dp, sp, n);
  }
  ctx.r4.u64 = s64 + n64;
  ctx.r5.u64 = n64 - head;
  ctx.r6.u64 = d64 + n64;
  if (words != 0) {
    ctx.r7.u64 = last;
    if ((src + head) & 3u) {
      ctx.r8.u64 = (last >> 8) & 0xFFu;
      ctx.r9.u64 = (last >> 16) & 0xFFu;
      ctx.r10.u64 = last >> 24;
    }
  }
  return true;
}
}  // namespace n_8295BAD8

// sub_82FA7660 - XDK C runtime memcmp (exact match to PGR4 n_828E2C00; exact=r3).
namespace n_82FA7660 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint32_t a = ctx.r3.u32, b = ctx.r4.u32, n = ctx.r5.u32;
  uint32_t i = 0;
  if (n >= 8) {
    for (uint32_t blk = 0; blk < (n >> 3); ++blk, i += 8) {
      uint32_t k = 0;
      for (; k < 8; ++k)
        if (sm_hand::R8(base, a + i + k) != sm_hand::R8(base, b + i + k)) break;
      if (k < 8) {
        ctx.r3.s64 = sm_hand::R8(base, a + i + k) < sm_hand::R8(base, b + i + k) ? -1 : 1;
        return true;
      }
    }
  }
  for (uint32_t t = n < 8 ? n : (n & 7u); t != 0; --t, ++i) {
    const uint64_t ca = sm_hand::R8(base, a + i), cb = sm_hand::R8(base, b + i);
    if (ca != cb || t == 1) {
      ctx.r3.u64 = ca - cb;
      return true;
    }
  }
  ctx.r3.s64 = 0;
  return true;
}
}  // namespace n_82FA7660

// sub_830BBA20 - XDK C runtime strcmp (exact match to PGR4 n_828E2BC0; exact=r3).
namespace n_830BBA20 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint32_t a = ctx.r3.u32, b = ctx.r4.u32;
  for (uint32_t i = 0;; ++i) {
    const int32_t ca = int32_t(sm_hand::R8(base, a + i)), cb = int32_t(sm_hand::R8(base, b + i));
    const int32_t d = ca - cb;
    if (d != 0 || cb == 0) {
      ctx.r3.s64 = d == 0 ? 0 : (d < 0 ? -1 : 1);
      return true;
    }
  }
}
}  // namespace n_830BBA20

// sub_830BBAD0 - XDK C runtime strlen (exact match to PGR3 n_824820B0; exact=r3).
namespace n_830BBAD0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint32_t a = ctx.r3.u32;
  uint32_t len = 0;
  while (sm_hand::R8(base, a + len) != 0) ++len;
  ctx.r3.u64 = len;
  return true;
}
}  // namespace n_830BBAD0

// sub_8295D420 - XDK C runtime strncmp (exact match to Katamari n_827E7C80; exact=r3).
namespace n_8295D420 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  if (ctx.r5.s32 <= 0) {
    ctx.r3.s64 = 0;
    return true;
  }
  const uint32_t n = ctx.r5.u32, a = ctx.r3.u32, b = ctx.r4.u32;
  for (uint32_t i = 0;; ++i) {
    const int64_t ca = sm_hand::R8(base, a + i), cb = sm_hand::R8(base, b + i), d = ca - cb;
    if (i + 1u == n || ca == 0 || d != 0) {
      ctx.r3.s64 = d;
      return true;
    }
  }
}
}  // namespace n_8295D420

// sub_8295DB70 - XDK C runtime memchr (exact match to PGR3 n_8247B9F0; exact=r3,r5,r6).
namespace n_8295DB70 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint32_t n = ctx.r5.u32;
  if (n == 0) {
    ctx.r3.s64 = 0;
    return true;
  }
  if (n > 0x7FFFFFFFu) [[unlikely]] return false;
  const int32_t c = ctx.r4.s32;
  const uint32_t p0 = ctx.r3.u32;
  uint32_t b = 0;
  uint32_t i = 0;
  bool hit = false;
  for (; i < n; ++i) {
    b = sm_hand::R8(base, p0 + i);
    if (int32_t(b) == c) {
      hit = true;
      break;
    }
  }
  ctx.r5.s64 = ctx.r5.s64 - 1;
  ctx.r6.u64 = b;
  if (hit)
    ctx.r3.u32 = p0 + i;
  else
    ctx.r3.s64 = 0;
  return true;
}
}  // namespace n_8295DB70

// sub_8295DBB0 - XDK C runtime strrchr (exact match to PGR3 n_8247C0F0; exact=r3).
namespace n_8295DBB0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  uint32_t p = ctx.r3.u32;
  const int32_t c = ctx.r4.s32;
  if (c == 0) {
    while (sm_hand::R8(base, p) != 0) ++p;
    ctx.r3.u32 = p;
    return true;
  }
  bool found = false;
  uint32_t last = 0;
  for (;; ++p) {
    const uint32_t b = sm_hand::R8(base, p);
    if (int32_t(b) == c) {
      found = true;
      last = p;
    } else if (b == 0) {
      break;
    }
  }
  if (found)
    ctx.r3.u32 = last;
  else
    ctx.r3.s64 = 0;
  return true;
}
}  // namespace n_8295DBB0

// sub_829616A0 - XDK C runtime strchr (exact match to Katamari n_827E7C40; exact=r3,r6).
namespace n_829616A0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  uint32_t p = ctx.r3.u32;
  const int32_t c = ctx.r4.s32;
  if (c == 0) {
    while (sm_hand::R8(base, p) != 0) ++p;
    ctx.r3.u32 = p;
    ctx.r6.u64 = 0;
    return true;
  }
  for (;;) {
    const uint32_t b = sm_hand::R8(base, p);
    if (b == 0) {
      ctx.r3.s64 = 0;
      ctx.r6.u64 = 0;
      return true;
    }
    if (int32_t(b) == c) {
      ctx.r3.u32 = p;
      ctx.r6.u64 = b;
      return true;
    }
    ++p;
  }
}
}  // namespace n_829616A0

// sub_82963720 - XDK C runtime _stricmp (exact match to Katamari n_827ED660; exact=r3).
namespace n_82963720 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmSdk)) [[unlikely]] return false;
  const uint32_t a = ctx.r3.u32, b = ctx.r4.u32;
  for (uint32_t i = 0;; ++i) {
    uint64_t cb = sm_hand::R8(base, b + i), ca = sm_hand::R8(base, a + i);
    uint64_t d = ca - cb;
    if (cb == 0) {
      ctx.r3.u64 = d;
      return true;
    }
    if (d == 0) continue;
    if (cb >= 65 && cb <= 90) cb |= 32;
    if (ca >= 65 && ca <= 90) ca |= 32;
    d = ca - cb;
    if (d != 0) {
      ctx.r3.u64 = d;
      return true;
    }
  }
}
}  // namespace n_82963720

// Direct3D 128-byte chunk copiers (exact matches to Katamari / PGR4 D3D SDK natives).
namespace n_82C5B320 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return sm_hand::ChunkCopy<false, true>(ctx, base, s);
}
}  // namespace n_82C5B320

namespace n_82C5B644 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return sm_hand::ChunkCopy<false, false>(ctx, base, s);
}
}  // namespace n_82C5B644

namespace n_82C5BB10 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return sm_hand::ChunkCopy<true, true>(ctx, base, s);
}
}  // namespace n_82C5BB10

namespace n_82C5BEA0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, S& s) {
  return sm_hand::ChunkCopy<true, false>(ctx, base, s);
}
}  // namespace n_82C5BEA0

// ---------------------------------------------------------------------------------------------------------------------
// Space Marine top console-profiled pure-leaf natives (guarded by banjo_hand_sm_hot)

// sub_8291FBD0 (39 Switch console samples): sorted float-key LUT binary search + linear interpolation (exact=f1).
namespace n_8291FBD0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmHot)) [[unlikely]] return false;
  const uint32_t obj = ctx.r3.u32;
  if (!detail::Straight(obj, 6u)) [[unlikely]] return false;
  const uint32_t count = sm_hand::R16(base, obj);
  ctx.fpscr.disableFlushMode();
  if (count == 0) {
    ctx.f1.f64 = 0.0;
    return true;
  }
  const int32_t val_off = int16_t(sm_hand::R16(base, obj + 4u));
  const uint32_t vbase = obj + uint32_t(val_off);
  if (count == 1) {
    const uint32_t vp = vbase + 4u;
    if (!detail::Straight(vp, 4u)) [[unlikely]] return false;
    ctx.f1.f64 = double(audio_filter::LoadF(::banjo::hot::Raw(base, vp)));
    return true;
  }
  const int32_t key_off = int16_t(sm_hand::R16(base, obj + 2u));
  const uint32_t base_k = obj + uint32_t(key_off) + 2u;
  const uint32_t end_k = obj + uint32_t(key_off) + (count << 2) - 2u;
  if (base_k >= end_k || !detail::Straight(base_k, count << 2) || !detail::Straight(vbase + 4u, count << 2))
      [[unlikely]]
    return false;
  const double x = ctx.f1.f64;
  uint32_t lo = base_k, hi = end_k;
  while (lo < hi) {
    const uint32_t mid = lo + (uint32_t(int32_t(hi - lo) >> 3) << 2);
    const double k = double(audio_filter::LoadF(::banjo::hot::Raw(base, mid)));
    if (k < x)
      lo = mid + 4u;
    else
      hi = mid;
  }
  const double k_hi = double(audio_filter::LoadF(::banjo::hot::Raw(base, lo)));
  if (x < k_hi && lo != base_k) {
    const double k_lo = double(audio_filter::LoadF(::banjo::hot::Raw(base, lo - 4u)));
    const int32_t idx_lo = int32_t(lo - 4u - base_k) >> 2;
    const int32_t idx_hi = int32_t(lo - base_k) >> 2;
    const double v_lo = double(audio_filter::LoadF(::banjo::hot::Raw(base, vbase + uint32_t((idx_lo + 1) << 2))));
    const double v_hi = double(audio_filter::LoadF(::banjo::hot::Raw(base, vbase + uint32_t((idx_hi + 1) << 2))));
    const double num = double(float(x - k_lo));
    const double den = double(float(k_hi - k_lo));
    const double t = double(float(num / den));
    const double dv = double(float(v_hi - v_lo));
    ctx.f1.f64 = REX_FMADDS(t, dv, v_lo);
  } else {
    const int32_t idx_hi = int32_t(lo - base_k) >> 2;
    ctx.f1.f64 = double(audio_filter::LoadF(::banjo::hot::Raw(base, vbase + uint32_t((idx_hi + 1) << 2))));
  }
  return true;
}
}  // namespace n_8291FBD0

// sub_82935B68 (16 Switch console samples): Vec3 epsilon (< 1e-6f) clamp to 0.0f.
namespace n_82935B68 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmHot)) [[unlikely]] return false;
  const uint32_t p = ctx.r3.u32, sp = ctx.r1.u32;
  if ((p & 3u) || sp < 32u || ((sp - 16u) & 15u) || !detail::Straight(p, 12u) || !detail::Straight(sp - 16u, 12u) ||
      sm_hand::Overlap(p, 12u, sp - 16u, 12u)) [[unlikely]]
    return false;
  ctx.fpscr.disableFlushMode();
  uint8_t* dp = ::banjo::hot::Raw(base, p);
  float a = audio_filter::LoadF(dp);
  float b = audio_filter::LoadF(dp + 4);
  float c = audio_filter::LoadF(dp + 8);
  const double eps = double(std::bit_cast<float>(0x358637BDu));
  if (std::fabs(double(a)) < eps) a = 0.0f;
  if (std::fabs(double(b)) < eps) b = 0.0f;
  if (std::fabs(double(c)) < eps) c = 0.0f;
  if (!s.Note(sp - 16u, 12u)) [[unlikely]] return true;
  uint8_t* sp_out = ::banjo::hot::Raw(base, sp - 16u);
  audio_filter::StoreF(sp_out, a);
  audio_filter::StoreF(sp_out + 4, b);
  audio_filter::StoreF(sp_out + 8, c);
  if (!s.Note(p, 12u)) [[unlikely]] return true;
  ::banjo::hot::Card(base, p, 12u);
  audio_filter::StoreF(dp, a);
  audio_filter::StoreF(dp + 4, b);
  audio_filter::StoreF(dp + 8, c);
  return true;
}
}  // namespace n_82935B68

// sub_82CCD558 (13 Switch console samples): Wwise 2nd-order IIR biquad audio filter.
namespace n_82CCD558 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmHot)) [[unlikely]] return false;
  const uint32_t st = ctx.r3.u32, cf = ctx.r4.u32, pbuf = ctx.r5.u32, count = ctx.r6.u32;
  if (count > 0x0FFFFFFFu || !detail::Straight(st, 16u) || !detail::Straight(cf, 16u) || !detail::Straight(pbuf, 4u))
      [[unlikely]]
    return false;
  const uint32_t buf = audio_filter::Load32(base, pbuf);
  const uint32_t bytes = count << 2;
  if (count) {
    if (!detail::Straight(buf, bytes) || sm_hand::Overlap(buf, bytes, st, 16u) ||
        sm_hand::Overlap(buf, bytes, cf, 16u) || sm_hand::Overlap(buf, bytes, pbuf, 4u)) [[unlikely]]
      return false;
  }
  ctx.fpscr.disableFlushMode();
  uint8_t* stp = ::banjo::hot::Raw(base, st);
  const uint8_t* cfp = ::banjo::hot::Raw(base, cf);
  double x1 = double(audio_filter::LoadF(stp));
  double x2 = double(audio_filter::LoadF(stp + 4));
  double y1 = double(audio_filter::LoadF(stp + 8));
  double y2 = double(audio_filter::LoadF(stp + 12));
  const double b0 = double(audio_filter::LoadF(cfp));
  const double b1 = double(audio_filter::LoadF(cfp + 4));
  const double a1 = double(audio_filter::LoadF(cfp + 8));
  const double a2 = double(audio_filter::LoadF(cfp + 12));
  if (count) {
    if (!s.Note(buf, bytes)) [[unlikely]] return true;
    ::banjo::hot::Card(base, buf, bytes);
    uint8_t* p = ::banjo::hot::Raw(base, buf);
    for (uint32_t i = 0; i < count; ++i) {
      const double x = double(audio_filter::LoadF(p + 4u * i));
      const double p1 = double(float(b1 * x1));
      const double s1 = double(float(x + x2));
      x2 = x1;
      x1 = x;
      const double m1 = REX_FMADDS(s1, b0, p1);
      const double m2 = REX_FMADDS(a2, y2, m1);
      y2 = y1;
      y1 = REX_FMADDS(a1, y1, m2);
      audio_filter::StoreF(p + 4u * i, float(y1));
    }
  }
  if (!s.Note(st, 16u)) [[unlikely]] return true;
  ::banjo::hot::Card(base, st, 16u);
  audio_filter::StoreF(stp, float(x1));
  audio_filter::StoreF(stp + 4, float(x2));
  audio_filter::StoreF(stp + 8, float(y1));
  audio_filter::StoreF(stp + 12, float(y2));
  if (!s.Note(pbuf, 4u)) [[unlikely]] return true;
  ::banjo::hot::Card(base, pbuf, 4u);
  audio_filter::Store32(::banjo::hot::Raw(base, pbuf), buf + bytes);
  return true;
}
}  // namespace n_82CCD558

// sub_82CD2968 (18 Switch console samples): Wwise audio channel constant/ramped gain mix.
namespace n_82CD2968 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!On(kSmHot)) [[unlikely]] return false;
  const uint32_t pcnt = ctx.r3.u32, src = ctx.r4.u32, dst = ctx.r5.u32, sp = ctx.r1.u32;
  if (!detail::Straight(pcnt, 2u) || sp < 64u || ((sp - 32u) & 15u) || !detail::Straight(sp - 32u, 32u)) [[unlikely]]
    return false;
  const uint32_t count = sm_hand::R16(base, pcnt);
  if constexpr (!std::is_same_v<S, ::banjo::hot::Fast>) {
    if (!s.Note(sp - 8u, 8u)) [[unlikely]] return true;
    std::memset(::banjo::hot::Raw(base, sp - 8u), 0, 8u);
  }
  const double d1 = ctx.f1.f64, d2 = ctx.f2.f64;
  if (d2 == 0.0 && d1 == 0.0) return true;
  const uint32_t bytes = count << 2;
  if (count == 0 || (count & 15u) || ((src | dst) & 15u) || !detail::Straight(src, bytes) ||
      !detail::Straight(dst, bytes) || sm_hand::Overlap(dst, bytes, src, bytes) ||
      sm_hand::Overlap(dst, bytes, sp - 32u, 32u)) [[unlikely]]
    return false;
  const uint32_t blocks = count >> 4;
  if (!s.Note(sp - 32u, 16u)) [[unlikely]] return true;
  uint8_t* scratch = ::banjo::hot::Raw(base, sp - 32u);
  if (!s.Note(dst, bytes)) [[unlikely]] return true;
  ::banjo::hot::Card(base, dst, bytes);
  uint8_t* dp = ::banjo::hot::Raw(base, dst);
  const uint8_t* sp_ptr = ::banjo::hot::Raw(base, src);
#if defined(__aarch64__)
  auto load = [](const uint8_t* at) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(at))); };
  auto store = [](uint8_t* at, float32x4_t v) { vst1q_u8(at, vrev32q_u8(vreinterpretq_u8_f32(v))); };
#if defined(REX_VMX_FUSED_MADD)
  auto madd = [](float32x4_t a, float32x4_t b, float32x4_t c) { return vfmaq_f32(c, a, b); };
#else
  auto madd = [](float32x4_t a, float32x4_t b, float32x4_t c) { return vaddq_f32(vmulq_f32(a, b), c); };
#endif
  if (d2 == 0.0) {
    const float g = float(d1);
    for (int k = 0; k < 4; ++k) audio_filter::StoreF(scratch + 4 * k, g);
    ctx.fpscr.enableFlushMode();
    const float32x4_t gv = vdupq_n_f32(g);
    for (uint32_t blk = 0; blk < blocks; ++blk, dp += 64, sp_ptr += 64) {
      const float32x4_t a0 = load(sp_ptr), a1 = load(sp_ptr + 16), a2 = load(sp_ptr + 32), a3 = load(sp_ptr + 48);
      const float32x4_t b0 = load(dp), b1 = load(dp + 16), b2 = load(dp + 32), b3 = load(dp + 48);
      store(dp, madd(a0, gv, b0));
      store(dp + 16, madd(a1, gv, b1));
      store(dp + 32, madd(a2, gv, b2));
      store(dp + 48, madd(a3, gv, b3));
    }
  } else {
    const float r0 = float(d1);
    const float r1 = float(d1 + d2);
    const float r2 = float(REX_FMADDS(d2, 2.0, d1));
    const float r3 = float(REX_FMADDS(d2, 3.0, d1));
    const float s4 = float(d2 * 4.0);
    for (int k = 0; k < 4; ++k) audio_filter::StoreF(scratch + 4 * k, s4);
    ctx.fpscr.enableFlushModeUnconditional();
    const float ginit[4] = {r0, r1, r2, r3};
    const float32x4_t sv = vdupq_n_f32(s4);
    const float32x4_t s2 = vaddq_f32(sv, sv);
    const float32x4_t s16 = vaddq_f32(s2, s2);
    float32x4_t g0 = vld1q_f32(ginit);
    float32x4_t g1 = vaddq_f32(g0, sv);
    float32x4_t g2 = vaddq_f32(g1, sv);
    float32x4_t g3 = vaddq_f32(g2, sv);
    for (uint32_t blk = 0; blk < blocks; ++blk, dp += 64, sp_ptr += 64) {
      const float32x4_t a0 = load(sp_ptr), a1 = load(sp_ptr + 16), a2 = load(sp_ptr + 32), a3 = load(sp_ptr + 48);
      const float32x4_t b0 = load(dp), b1 = load(dp + 16), b2 = load(dp + 32), b3 = load(dp + 48);
      store(dp, madd(a0, g0, b0));
      store(dp + 16, madd(a1, g1, b1));
      store(dp + 32, madd(a2, g2, b2));
      store(dp + 48, madd(a3, g3, b3));
      g0 = vaddq_f32(g0, s16);
      g1 = vaddq_f32(g1, s16);
      g2 = vaddq_f32(g2, s16);
      g3 = vaddq_f32(g3, s16);
    }
  }
#else
  if (d2 == 0.0) {
    const float g = float(d1);
    for (int k = 0; k < 4; ++k) audio_filter::StoreF(scratch + 4 * k, g);
    ctx.fpscr.enableFlushMode();
    for (uint32_t i = 0; i < count; ++i) {
      const float a = audio_filter::LoadF(sp_ptr + 4u * i);
      const float b = audio_filter::LoadF(dp + 4u * i);
      audio_filter::StoreF(dp + 4u * i, a * g + b);
    }
  } else {
    float g[4][4];
    const float s4 = float(d2 * 4.0);
    for (int k = 0; k < 4; ++k) audio_filter::StoreF(scratch + 4 * k, s4);
    ctx.fpscr.enableFlushModeUnconditional();
    g[0][0] = float(d1);
    g[0][1] = float(d1 + d2);
    g[0][2] = float(REX_FMADDS(d2, 2.0, d1));
    g[0][3] = float(REX_FMADDS(d2, 3.0, d1));
    for (int k = 0; k < 4; ++k) {
      g[1][k] = g[0][k] + s4;
      g[2][k] = g[1][k] + s4;
      g[3][k] = g[2][k] + s4;
    }
    const float s2 = s4 + s4;
    const float s16 = s2 + s2;
    for (uint32_t blk = 0; blk < blocks; ++blk, dp += 64, sp_ptr += 64) {
      for (uint32_t v = 0; v < 4; ++v) {
        for (uint32_t k = 0; k < 4; ++k) {
          const float a = audio_filter::LoadF(sp_ptr + 16u * v + 4u * k);
          const float b = audio_filter::LoadF(dp + 16u * v + 4u * k);
          audio_filter::StoreF(dp + 16u * v + 4u * k, a * g[v][k] + b);
          g[v][k] += s16;
        }
      }
    }
  }
#endif
  return true;
}
}  // namespace n_82CD2968

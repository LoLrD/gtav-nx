// Transformers: Dark of the Moon (Transformers3DOTM-NX; Unreal Engine 3, title update's image): the engine's
// lzo1x_decompress, sub_82F79CA8. Reference code, not built: see natives/README.md. Port 1162 (2026-12-26): the address
// and the arguments are Transformers3DOTM-NX's finding; the code here is new, from the published description of the LZO1X
// stream (the peer calls FFmpeg's av_lzo1x_decode through staging buffers that never shrink; this one reads and writes
// guest memory in place and needs no library).
//
//   r3 = source, r4 = its bytes, r5 = destination, r6 = where the destination's size is (big-endian 32-bit: the room on
//   entry, the bytes written on return) -> r3 = 0
//
// Every Unreal Engine 3 game that packs with LZO has this function at another address: look for the calls that pass a
// chunk's packed and unpacked sizes. lzo1x_decompress_safe reads the room from [r6]; the plain one does not, and a caller
// may then leave anything there: check your game's, or the native declines (a room of 0 or over 256 MB).
//
// It declines, and the original runs from the start, on anything a well-formed stream does not have: a read past the
// source, a write past the room, a match before the destination, bytes left after the end mark, or ranges that overlap.
// What it wrote until then the original writes again. Not reproduced: the volatile registers but r3, and the original's
// frame below r1. Nothing is written past the bytes the stream makes.
//
// Proven on the PC by tools/tests/natives_lzo1x_test.cpp: 4,000 random streams of every instruction the format has,
// against the plain text, then each cut short, with too little room and with bytes changed (AddressSanitizer: no access
// outside either buffer), and against FFmpeg's decoder, which gives the same bytes but refuses one shape the format allows
// (a first run of literals followed by a short match). Not run in the game.
//
// Needs banjo::hot::Raw and banjo::hot::Card (app/src/cpu/banjo_hot_common.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lzo1x {

// `len` bytes from `dist` back, onto themselves where they are nearer than that.
[[gnu::always_inline]] inline void CopyMatch(uint8_t* d, size_t dist, size_t len) {
  const uint8_t* s = d - dist;
  if (dist >= len) {
    std::memcpy(d, s, len);
    return;
  }
  if (dist == 1) {
    std::memset(d, *s, len);
    return;
  }
  // The bytes made so far repeat with the period `dist`: the piece that can be copied doubles each time.
  size_t have = dist;
  while (len > have) {
    std::memcpy(d, s, have);
    d += have;
    len -= have;
    have *= 2;
  }
  std::memcpy(d, s, len);
}

// The bytes written, or -1 for a stream it does not take. `made`: how far it got, for the caller's bookkeeping.
inline int64_t Decode(const uint8_t* src, size_t src_len, uint8_t* dst, size_t room, size_t& made) {
  const uint8_t *ip = src, *const ie = src + src_len;
  uint8_t *op = dst, *const oe = dst + room;
  made = 0;
  // A length whose low bits are 0 goes on: 255 for every zero byte, then the last byte.
  const auto more = [&](size_t& len, size_t base) {
    size_t zeros = 0;
    while (ip < ie && *ip == 0) ++ip, ++zeros;
    if (ip >= ie || zeros > (size_t(1) << 26)) return false;
    len = base + zeros * 255 + *ip++;
    return true;
  };
  const auto literals = [&](size_t len) {
    if (len > size_t(ie - ip) || len > size_t(oe - op)) return false;
    std::memcpy(op, ip, len);
    ip += len;
    op += len;
    made = size_t(op - dst);
    return true;
  };
  // What came before: 0 = a match with no literals after it (or the start), 1-3 = that many literals after a match,
  // 4 = a run of literals.
  uint32_t state = 0;
  if (ip < ie && *ip > 17) {
    const size_t len = size_t(*ip++) - 17;
    if (!literals(len)) return -1;
    state = len < 4 ? uint32_t(len) : 4;
  }
  for (;;) {
    if (ip >= ie) return -1;
    const uint32_t t = *ip++;
    size_t len, dist;
    uint32_t after;
    if (t >= 64) {
      if (ip >= ie) return -1;
      len = (t >> 5) + 1;
      dist = ((t >> 2) & 7) + (size_t(*ip++) << 3) + 1;
      after = t & 3;
    } else if (t >= 16) {
      const bool far = t < 32;
      const uint32_t bits = far ? 7 : 31;
      len = t & bits;
      if (len == 0 && !more(len, bits)) return -1;
      len += 2;
      if (ie - ip < 2) return -1;
      const uint32_t w = uint32_t(ip[0]) | uint32_t(ip[1]) << 8;
      ip += 2;
      after = w & 3;
      dist = (w >> 2) + 1;
      if (far) {
        dist += (size_t(t & 8) << 11) - 1;
        if (dist == 0) {  // the end mark: 11 00 00
          if (len != 3 || after != 0 || ip != ie) return -1;
          return op - dst;
        }
        dist += 0x4000;
      }
    } else if (state == 0) {
      len = t;
      if (len == 0 && !more(len, 15)) return -1;
      if (!literals(len + 3)) return -1;
      state = 4;
      continue;
    } else {
      if (ip >= ie) return -1;
      len = state == 4 ? 3 : 2;
      dist = (t >> 2) + (size_t(*ip++) << 2) + (state == 4 ? 0x801 : 1);
      after = t & 3;
    }
    if (dist > size_t(op - dst) || len > size_t(oe - op)) return -1;
    CopyMatch(op, dist, len);
    op += len;
    made = size_t(op - dst);
    if (after != 0 && !literals(after)) return -1;
    state = after;
  }
}

// The whole function: false = not touched as far as the caller can see, run the original.
template <class CTX>
inline bool Native(CTX& ctx, uint8_t* base) {
  const uint32_t src = ctx.r3.u32, src_len = ctx.r4.u32, dst = ctx.r5.u32, size_at = ctx.r6.u32;
  const auto straight = [](uint32_t a, uint64_t n) {
    const uint64_t end = uint64_t(a) + n;
    return end <= 0xFFFFFFFFull && (a >= 0xE0000000u || end <= 0xE0000000ull);
  };
  const auto apart = [](uint32_t a, uint64_t n, uint32_t b, uint64_t m) {
    return uint64_t(a) + n <= b || uint64_t(b) + m <= a;
  };
  if (!src || !dst || !size_at || !src_len || !straight(size_at, 4)) return false;
  uint32_t room;
  std::memcpy(&room, ::banjo::hot::Raw(base, size_at), 4);
  room = __builtin_bswap32(room);
  if (!room || room > 0x10000000u || !straight(src, src_len) || !straight(dst, room) || !apart(src, src_len, dst, room) ||
      !apart(size_at, 4, dst, room))
    return false;
  size_t made = 0;
  const int64_t n = Decode(::banjo::hot::Raw(base, src), src_len, ::banjo::hot::Raw(base, dst), room, made);
  if (made) ::banjo::hot::Card(base, dst, uint32_t(made));
  if (n < 0) return false;
  const uint32_t n_be = __builtin_bswap32(uint32_t(n));
  std::memcpy(::banjo::hot::Raw(base, size_at), &n_be, 4);
  ::banjo::hot::Card(base, size_at, 4);
  ctx.r3.u64 = 0;
  return true;
}

}  // namespace lzo1x

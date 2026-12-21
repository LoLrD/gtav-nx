#pragma once

#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace gtav {

// Stores Vectors 16-byte vectors at 'to' only when a byte of them differs; whether it stored them.
template <uint32_t Vectors>
[[gnu::always_inline]] inline bool StoreVectorsIfChanged(uint8_t* to, const uint8_t* from) {
#if defined(__aarch64__)
  uint8x16_t next[Vectors];
  uint8x16_t differ = vdupq_n_u8(0);
  for (uint32_t i = 0; i < Vectors; ++i) {
    next[i] = vld1q_u8(from + 16 * i);
    differ = vorrq_u8(differ, veorq_u8(vld1q_u8(to + 16 * i), next[i]));
  }
  if (!vmaxvq_u32(vreinterpretq_u32_u8(differ))) return false;
  for (uint32_t i = 0; i < Vectors; ++i) vst1q_u8(to + 16 * i, next[i]);
  return true;
#else
  uint64_t now[Vectors * 2], next[Vectors * 2], differ = 0;
  std::memcpy(now, to, sizeof(now));
  std::memcpy(next, from, sizeof(next));
  for (uint32_t i = 0; i < Vectors * 2; ++i) differ |= now[i] ^ next[i];
  if (!differ) return false;
  std::memcpy(to, next, sizeof(next));
  return true;
#endif
}

}  // namespace gtav

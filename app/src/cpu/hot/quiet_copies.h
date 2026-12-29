#pragma once

#include <cstdint>
#include <cstring>

#if defined(__SWITCH__) && defined(__aarch64__) && !defined(RENUT_NATIVES_LIBC_COPIES)
[[gnu::always_inline]] inline void RexCopyUp(uint8_t* d, const uint8_t* s, uint64_t n) {
  register uint8_t* rd_ __asm__("x0") = d;
  register const uint8_t* rs_ __asm__("x1") = s;
  register uint64_t rn_ __asm__("x2") = n;
  __asm__ __volatile__("bl RexQuietCopy" : "+r"(rd_), "+r"(rs_), "+r"(rn_), "+m"(*(uint8_t(*)[])d) : "m"(*(const uint8_t(*)[])s) : "x16", "x30", "v30", "v31", "cc");
}
[[gnu::always_inline]] inline void RexFillUp(uint8_t* d, uint8_t v, uint64_t n) {
  register uint8_t* rd_ __asm__("x0") = d;
  register uint32_t rv_ __asm__("w1") = v;
  register uint64_t rn_ __asm__("x2") = n;
  __asm__ __volatile__("bl RexQuietFill" : "+r"(rd_), "+r"(rn_), "+m"(*(uint8_t(*)[])d) : "r"(rv_) : "x16", "x30", "v30", "cc");
}
#else
[[gnu::always_inline]] inline void RexCopyUp(uint8_t* d, const uint8_t* s, uint64_t n) { std::memmove(d, s, n); }
[[gnu::always_inline]] inline void RexFillUp(uint8_t* d, uint8_t v, uint64_t n) { std::memset(d, v, n); }
#endif

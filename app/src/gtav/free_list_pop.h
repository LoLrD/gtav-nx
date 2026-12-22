#pragma once

#include <cstdint>

#if defined(__aarch64__)

namespace gtav::free_list {

constexpr uint32_t kNone = 0xFFFFFFFFu;

inline uint32_t PopIndex(uint8_t* list, uint32_t limit) {
  uint32_t old, index, next, failed;
  const uint8_t* link;
  __asm__ volatile(
      "1:\n\t"
      "ldaxr %w[old], [%[list]]\n\t"
      "rev %w[index], %w[old]\n\t"
      "cmp %w[index], %w[limit]\n\t"
      "b.hs 2f\n\t"
      "add %[link], %[links], %w[index], uxtw #1\n\t"
      "ldrh %w[next], [%[link]]\n\t"
      "lsl %w[next], %w[next], #16\n\t"
      "stlxr %w[failed], %w[next], [%[list]]\n\t"
      "cbnz %w[failed], 1b\n\t"
      "b 3f\n"
      "2:\n\t"
      "clrex\n\t"
      "mov %w[index], #-1\n"
      "3:"
      : [old] "=&r"(old), [index] "=&r"(index), [next] "=&r"(next), [failed] "=&r"(failed), [link] "=&r"(link)
      : [list] "r"(list), [links] "r"(list + 8), [limit] "r"(limit)
      : "cc", "memory");
  return index;
}

inline uint32_t PopNode(uint8_t* list, const uint8_t* base, uint64_t high_offset) {
  uint64_t old, node, count, next;
  uint32_t failed;
  __asm__ volatile(
      "1:\n\t"
      "ldaxr %[old], [%[list]]\n\t"
      "rev %[old], %[old]\n\t"
      "lsr %[node], %[old], #32\n\t"
      "cbz %[node], 2f\n\t"
      "sub %w[count], %w[old], #1\n\t"
      "lsr %w[next], %w[node], #29\n\t"
      "cmp %w[next], #7\n\t"
      "csel %[next], %[high], xzr, eq\n\t"
      "add %[next], %[next], %[node]\n\t"
      "ldr %w[next], [%[base], %[next]]\n\t"
      "rev %w[count], %w[count]\n\t"
      "orr %[next], %[next], %[count], lsl #32\n\t"
      "stlxr %w[failed], %[next], [%[list]]\n\t"
      "cbnz %w[failed], 1b\n\t"
      "b 3f\n"
      "2:\n\t"
      "clrex\n"
      "3:"
      : [old] "=&r"(old), [node] "=&r"(node), [count] "=&r"(count), [next] "=&r"(next), [failed] "=&r"(failed)
      : [list] "r"(list), [base] "r"(base), [high] "r"(high_offset)
      : "cc", "memory");
  return uint32_t(node);
}

}  // namespace gtav::free_list

#endif

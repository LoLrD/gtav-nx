// renut-ultimate (2026-12-13, game-code idea 207): the 360 compiler's interlocked loops (lwarx; addi; stwcx.; bne-) as one pair
// of exclusives. tools/interlocked.py writes REX_INTERLOCKED_ADD / _SET in their place, the old statements behind #else.
//
// The generator's form reads the word (a plain load, which brings the line in to be read), swaps, adds, and gives both values
// to a compare-and-swap: a second, exclusive load, a compare, a store that needs the line again, now to be written. A word two
// cores count in (an object's reference count, a lock's owner) moved between them twice a turn. Here the line is asked for once,
// to be written (prfm pst, as the Linux kernel's atomics do on this core), and the sum is made between the exclusive load and
// the exclusive store: five instructions fewer a turn, no compare that can fail.
//
// The same result as a turn of the old loop that got through: the word, the register with the sum, `reserved` with the word as
// it was. The order is the compare-and-swap's (REX_GUEST_CAS_ORDER, tools/guest_cas.py): relaxed, or acquire in a game that has
// isync. The PC keeps the old form (its lock prefix does all this), and so do builds with the copies' guard forms
// (CMake: REX_INTERLOCKED_OFF), whose bodies have to log each access.
#pragma once

#include <cstdint>

#if defined(__aarch64__) && !defined(REX_GUEST_CAS_LEGACY) && !defined(REX_GUEST_CAS_SEQ_CST) && !defined(REX_NX_CENSUS_ON) && \
    !defined(REX_INTERLOCKED_OFF)
#define REX_INTERLOCKED 1

namespace rex::ppc {

// The word before, as it lies in memory (big-endian); the sum is stored. Sub: a constant below zero as a subtraction, so that
// it fits into the instruction.
#define REX_IL_ASM_(LOAD, OP)                                                                                           \
  __asm__ __volatile__("prfm pstl1keep, %3\n1:\t" LOAD " %w0, %3\n\trev %w1, %w0\n\t" OP " %w1, %w1, %w4\n\trev %w1, %w1\n\t" \
                       "stxr %w2, %w1, %3\n\tcbnz %w2, 1b"                                                               \
                       : "=&r"(old), "=&r"(sum), "=&r"(failed), "+Q"(*p)                                                \
                       : "rI"(k))
template <bool kAcquire, bool kSub>
[[gnu::always_inline]] inline uint32_t InterlockedAdd(uint32_t* p, uint32_t k) {
  uint32_t old, sum, failed;
  if constexpr (kAcquire && kSub) REX_IL_ASM_("ldaxr", "sub");
  else if constexpr (kAcquire) REX_IL_ASM_("ldaxr", "add");
  else if constexpr (kSub) REX_IL_ASM_("ldxr", "sub");
  else REX_IL_ASM_("ldxr", "add");
  return old;
}
#undef REX_IL_ASM_
// The word before; `to` (as it shall lie in memory) is stored.
template <bool kAcquire>
[[gnu::always_inline]] inline uint32_t InterlockedSet(uint32_t* p, uint32_t to) {
  uint32_t old, failed;
  if constexpr (kAcquire)
    __asm__ __volatile__("prfm pstl1keep, %2\n1:\tldaxr %w0, %2\n\tstxr %w1, %w3, %2\n\tcbnz %w1, 1b" : "=&r"(old), "=&r"(failed), "+Q"(*p) : "r"(to));
  else
    __asm__ __volatile__("prfm pstl1keep, %2\n1:\tldxr %w0, %2\n\tstxr %w1, %w3, %2\n\tcbnz %w1, 1b" : "=&r"(old), "=&r"(failed), "+Q"(*p) : "r"(to));
  return old;
}

}  // namespace rex::ppc

#define REX_INTERLOCKED_ACQUIRE_ (REX_GUEST_CAS_ORDER != __ATOMIC_RELAXED)
// T: the register that gets the word as it was, S: the one that gets the sum (T itself, mostly), K: a constant, or another
// register's 64 bits; CARD: the store's mark.
#define REX_INTERLOCKED_ADD(T, S, RES, EA, K, CARD)                                                                     \
  do {                                                                                                                  \
    const uint32_t rex_il_ea_ = (EA);                                                                                   \
    const int64_t rex_il_k_ = (int64_t)(K);                                                                             \
    uint32_t* const rex_il_p_ = reinterpret_cast<uint32_t*>(REX_RAW_ADDR(rex_il_ea_));                                  \
    CARD(rex_il_ea_);                                                                                                   \
    if (__builtin_constant_p(rex_il_k_) && rex_il_k_ < 0)                                                               \
      (RES).u32 = rex::ppc::InterlockedAdd<REX_INTERLOCKED_ACQUIRE_, true>(rex_il_p_, (uint32_t)-rex_il_k_);                  \
    else                                                                                                                \
      (RES).u32 = rex::ppc::InterlockedAdd<REX_INTERLOCKED_ACQUIRE_, false>(rex_il_p_, (uint32_t)rex_il_k_);                   \
    (T).u64 = __builtin_bswap32((RES).u32);                                                                             \
    (S).s64 = (T).s64 + rex_il_k_;                                                                                      \
  } while (0)
// T: the register that gets the word as it was, V: what is stored (the register's low 32 bits).
#define REX_INTERLOCKED_SET(T, RES, EA, V, CARD)                                                                        \
  do {                                                                                                                  \
    const uint32_t rex_il_ea_ = (EA);                                                                                   \
    uint32_t* const rex_il_p_ = reinterpret_cast<uint32_t*>(REX_RAW_ADDR(rex_il_ea_));                                  \
    CARD(rex_il_ea_);                                                                                                   \
    (RES).u32 = rex::ppc::InterlockedSet<REX_INTERLOCKED_ACQUIRE_>(rex_il_p_, __builtin_bswap32((uint32_t)(V)));        \
    (T).u64 = __builtin_bswap32((RES).u32);                                                                             \
  } while (0)
// In front of any other lwarx loop: its line, to be written.
#define REX_INTERLOCKED_SOON(EA) __asm__ __volatile__("prfm pstl1keep, %0" : : "Q"(*reinterpret_cast<const uint32_t*>(REX_RAW_ADDR(EA))))
#endif
#if !defined(REX_INTERLOCKED_SOON)
#define REX_INTERLOCKED_SOON(EA) ((void)0)
#endif

// renut-ultimate (2026-12-13, game-code idea 169; docs/game-code-ideas.md): the guest's time base read inline.
//
// mftb is REX_QUERY_TIMEBASE(): two calls into the runtime (QueryGuestTickCount, UpdateGuestClock), the register, the
// mark, the base and the scaling. Games time themselves with it at every level (Beautiful Katamari: 3,700 reads a frame
// on the console). This is clock.cpp's fast read (rr6-nx's port 48, with port 57's mark), the same count, in the code that
// asks for it: one cache line of shared state, no call. Whatever it does not cover goes to the runtime, which keeps that
// line: another clock source, scaling off, reads counted, a read more than 5 ms after the last mark.
// RENUT_CLOCK_CALL (CMake RENUT_CLOCK_INLINE=OFF): the call, as before.
#pragma once

#include <atomic>
#include <cstdint>

#include <rex/chrono/clock.h>
#include <rex/platform.h>

namespace rex::chrono {

// Guest ticks = guest + (host ticks - host) * num / den.
struct TickBase {
  uint64_t host;
  uint64_t guest;
  uint64_t num;
  uint64_t den;
  uint64_t max_delta;  // the largest host delta whose product with num fits in 64 bits
  uint64_t recip = 0;  // rr6-nx (2026-11-08): floor(2^64 / den) for den >= 2 (DivideByDen); 0: divide
};

struct alignas(64) GuestClockLine {
  std::atomic<uint64_t> limit{0};               // the last host count an inline read may answer; 0: none
  std::atomic<const TickBase*> base{nullptr};  // written before limit
};
#if REX_PLATFORM_SWITCH
[[gnu::visibility("hidden")]]
#endif
extern GuestClockLine g_guest_clock_line;

#if defined(__SWITCH__) && defined(__aarch64__) && !defined(RENUT_CLOCK_CALL)
[[gnu::always_inline]] inline uint64_t ReadGuestClock() {
  uint64_t now;
  __asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(now));
  if (now <= g_guest_clock_line.limit.load(std::memory_order_acquire)) [[likely]] {
    const TickBase& b = *g_guest_clock_line.base.load(std::memory_order_relaxed);
    const uint64_t delta = now - b.host;  // a count from before the base: a huge delta, the call
    if (delta <= b.max_delta) [[likely]] {
      const uint64_t x = delta * b.num;
      uint64_t q = uint64_t((static_cast<unsigned __int128>(x) * b.recip) >> 64);
      if (x - q * b.den >= b.den) ++q;
      return b.guest + q;
    }
  }
  return Clock::QueryGuestTickCount();
}
#else
[[gnu::always_inline]] inline uint64_t ReadGuestClock() { return Clock::QueryGuestTickCount(); }
#endif

}  // namespace rex::chrono

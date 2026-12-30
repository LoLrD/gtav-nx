// sub_824367F8 - the C runtime's tan(double): f1 = the angle, returns f1.
//
// The library's method (Cody and Waite), which gives the last bits and is kept to the rounding step:
//     n = the integer nearest to x * 2 / pi          y = x - n * pi / 2, pi / 2 in two parts
//     z = y * y      p = y * (1 + z * (P1 + z * (P2 + z * P3)))      q = 1 + z * (Q1 + z * (Q2 + z * (Q3 + z * Q4)))
//     tan x = p / q for an even n, -q / p for an odd one
//
// What the game does with it (47 calls recorded): the angle is always a float widened to double, between 0 and 1 (n is 0 in 25 calls and
// 1 in 22), and it is asked for again and again: 24 calls have an angle that was there before, one angle comes 11 times. So:
//   - The last answers are kept (Answer), 16 of them. An angle that is a float is found by 32 bits of it; an answer lies in two
//     words, each with those 32 bits and one half of the result. A thread that reads while another writes finds a word of another
//     angle and calculates; two words of the same angle always hold halves of the same number. No lock, no order needed.
//   - Below pi / 4 n is 0 and y is x; from there to 3 / 4 pi n is 1: two subtractions. The reduction by n is left to the rest.
//   - The original saves, sets and restores the FPU's control word around it (four reads of the FPCR and what the guest's
//     instructions make of it in memory), to have its rounding to nearest. That is the mode anyway: asked once, declined if not.
//
// Declined, before anything is written, and in no call recorded: infinite, NaN, above 298156826 (the library reports an error), a
// denormal y, another rounding mode.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 125 cycles against 48 (40 %).
#pragma once

#include <atomic>

namespace tt::native {

namespace tan_824367F8 {

constexpr double kTwoOverPi = 0x1.45f306dc9c883p-1;
constexpr double kHalfPiHigh = 0x1.921fb544p+0, kHalfPiLow = 0x1.0b4611a6p-34;  // 0x825C0C40, + 8
constexpr double kTiny = 0x1.6a09e667f3bcdp-27;      // below it tan y is y
constexpr double kMost = 0x1.1c5831add62e4p+28;
constexpr double kSurelyFirst = 0.785;               // x * 2 / pi rounds to 0

// Angles from 2^-10 to 2^28 that are floats: 1 and up, all different; anything else is above kKeys.
constexpr uint64_t kLowest = std::bit_cast<uint64_t>(0x1p-10) - (1ull << 29);
constexpr uint64_t kKeys = (std::bit_cast<uint64_t>(0x1p28) - kLowest) >> 29;
TT_INLINE uint64_t Key(uint64_t x) { return std::rotr(x - kLowest, 29); }  // (what a float has not got ends up in the highest bits)

// Not zero, but below 2^-1022. Asked of the bits: with flushing on (always, on the Switch) a comparison takes such a number for zero.
TT_INLINE bool Denormal(double v) { return (std::bit_cast<uint64_t>(v) << 1) - 1 < (1ull << 53) - 1; }

// The original leaves its argument in the caller's frame, where the ABI has a place for it.
TT_INLINE void Leave(uint8_t* base, const PPCContext& ctx) {
  const uint64_t x = __builtin_bswap64(ctx.f1.u64);
  std::memcpy(at(base, ctx.r1.u32 + 16), &x, 8);
}

struct Answer {
  std::atomic<uint64_t> high, low;  // key << 32 | half of the result; key 0: none
};
alignas(64) inline constinit Answer g_answers[16]{};
TT_INLINE Answer& Place(uint64_t key) { return g_answers[(key ^ key >> 13) & 15]; }

// False: declined.
[[gnu::noinline]] inline bool Calculate(PPCContext& ctx, uint8_t* base, uint64_t key) {
  const double x = ctx.f1.f64, size = __builtin_fabs(x);
  if (!(size <= kMost) || (ctx.fpscr.csr & PPCFPSCRRegister::RoundMaskVal) != 0) [[unlikely]] return false;
  double y = x;
  bool odd = false;
  if (x > 0.7855 && x < 2.35) [[likely]] {  // n = 1: the products are pi / 2's parts themselves
    y = (x - kHalfPiHigh) - kHalfPiLow;
    odd = true;
  } else if (size > kSurelyFirst) {
    const double n = __builtin_roundeven(x * kTwoOverPi);
    odd = int64_t(n) & 1;
    y = -__builtin_fma(kHalfPiLow, n, __builtin_fma(kHalfPiHigh, n, -x));
  }
  double p = y, q = 1.0;
  if (__builtin_fabs(y) >= kTiny) [[likely]] {
    const double z = y * y;
    q = __builtin_fma(z, 0x1.0b774f07678e9p-21, -0x1.46f6499094841p-12);
    p = -__builtin_fma(z, 0x1.2bab72ea2c724p-16, -0x1.c0e82a63baadfp-9);
    q = __builtin_fma(q, z, 0x1.a479ea17e2159p-6);
    p = __builtin_fma(p, z, -0x1.112b5e54d0900p-3);
    q = __builtin_fma(q, z, -0x1.ddeb047fbd9d5p-2);
    p = __builtin_fma(p, z, 1.0) * y;
    q = __builtin_fma(q, z, 1.0);
  } else if (Denormal(y)) {
    return false;
  }
  const double result = odd ? q / -p : p / q;
  Leave(base, ctx);
  ctx.f1.f64 = result;
  if (key - 1 < kKeys) {
    const uint64_t r = std::bit_cast<uint64_t>(result);
    Answer& a = Place(key);
    a.high.store(key << 32 | r >> 32, std::memory_order_relaxed);
    a.low.store(key << 32 | uint32_t(r), std::memory_order_relaxed);
  }
  return true;
}

}  // namespace tan_824367F8

inline bool n_824367F8(PPCContext& ctx, uint8_t* base) {
  using namespace tan_824367F8;
  ctx.fpscr.disableFlushMode();
  const uint64_t key = Key(ctx.f1.u64);
  if (key - 1 < kKeys) [[likely]] {
    const Answer& a = Place(key);
    const uint64_t high = a.high.load(std::memory_order_relaxed), low = a.low.load(std::memory_order_relaxed);
    if ((((high ^ key << 32) | (low ^ key << 32)) >> 32) == 0) {
      Leave(base, ctx);
      ctx.f1.u64 = high << 32 | uint32_t(low);
      return true;
    }
  }
  return Calculate(ctx, base, key);
}

}  // namespace tt::native

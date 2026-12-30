// sub_82434D78 - the C runtime's asin and acos: f1 = the sine or cosine, r4 = 0 asin, 1 acos (sub_82435058 and sub_82435060 set it); returns f1.
//
// The library's method, kept to the rounding step, for a = |x|:
//     a <= 1/2:   s = a,                  g = a * a               asin a = r
//     a >  1/2:   s = sqrt(2 * (1 - a)),  g = (1 - a) / 2         acos a = r,  asin a = pi / 2 - r
//     r = s + g * P(g) * s / Q(g)         P of degree 4, Q of degree 5
//     and pi / 2 +- r, pi - r in two halves: (pi / 4 +- r) + pi / 4
// The library's own steps for a > 1/2 are sqrt(g), times -2 by adding to the exponent, and -r in the end; both differ from the above by
// factors of 2 and signs alone, which no rounding sees.
//
// What the game does with it (47 calls recorded): 35 acos above 1/2 (31 of them at the same depth of the stack), 5 acos below -1/2,
// 7 asin of -0, nothing between. The numbers themselves hardly ever come twice, so nothing is kept from call to call. So:
//   - asin of a zero is the zero, found with two integer comparisons.
//   - acos above 1/2 falls straight through: one branch for |x|, one for its sign, and the root, P and Q side by side. No sign is turned
//     at the end, no zero is added.
//   - The original saves, sets and restores the FPU's control word around it (four reads of the FPCR and what the guest's
//     instructions make of it in memory), and carries numbers through memory to look at their exponents. Rounding to nearest
//     is the mode anyway: asked once, declined if not.
//
// Declined, before anything is written, and in no call recorded: NaN and |x| > 1 (the library reports an error), denormals, r4 other than 0
// and 1, another rounding mode.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// acos 157 cycles against 68 (43 %), asin of a zero 57 against 6.
#pragma once

namespace tt::native {

namespace asin_82434D78 {

constexpr double kQuarterPi = 0x1.921fb54442d18p-1, kHalfPi = 0x1.921fb54442d18p+0;

// s + g * P(g) * s / Q(g)
TT_INLINE double Series(double g, double s) {
  double q = g - 0x1.7d2e86ef9861fp+4;
  double p = -__builtin_fma(g, 0x1.64bbdb5e61e65p-1, -0x1.44e1764ec3927p+3);
  q = __builtin_fma(q, g, 0x1.2de7c96591c70p+7);
  p = __builtin_fma(p, g, -0x1.3d82ca9a6da9fp+5);
  q = __builtin_fma(q, g, -0x1.7ddcefc56a848p+8);
  p = __builtin_fma(p, g, 0x1.c9aa7360ad48ap+5);
  q = __builtin_fma(q, g, 0x1.a124f101eb843p+8);
  p = __builtin_fma(p, g, -0x1.b5e55a83a0a62p+4);
  q = __builtin_fma(q, g, -0x1.486c03e2b87ccp+7);
  return p * g * s / q + s;
}

// Not zero, but below 2^-1022. Asked of the bits: with flushing on (always, on the Switch) a comparison takes such a number for zero.
TT_INLINE bool Denormal(double v) { return (std::bit_cast<uint64_t>(v) << 1) - 1 < (1ull << 53) - 1; }

// The original leaves its argument in the caller's frame, where the ABI has a place for it.
TT_INLINE bool Return(PPCContext& ctx, uint8_t* base, double result) {
  const uint64_t x = __builtin_bswap64(ctx.f1.u64);
  std::memcpy(at(base, ctx.r1.u32 + 16), &x, 8);
  ctx.f1.f64 = result;
  return true;
}

// |x| <= 1/2.
[[gnu::noinline]] inline bool Small(PPCContext& ctx, uint8_t* base, double x, bool acos) {
  const double a = __builtin_fabs(x);
  if (Denormal(x)) [[unlikely]] return false;
  double r = Series(a * a, a);  // (as good as a itself below 2^-26, where the original stops)
  const bool negative = x < 0.0;
  if (acos) r = (negative ? kQuarterPi + r : kQuarterPi - r) + kQuarterPi;
  else if (negative) r = -r;
  return Return(ctx, base, r);
}

}  // namespace asin_82434D78

inline bool n_82434D78(PPCContext& ctx, uint8_t* base) {
  using namespace asin_82434D78;
  const uint32_t acos = ctx.r4.u32;
  ctx.fpscr.disableFlushMode();
  if ((ctx.f1.u64 << 1 | acos) == 0) return Return(ctx, base, ctx.f1.f64);
  const double x = ctx.f1.f64, a = __builtin_fabs(x);
  if ((acos >> 1 | (ctx.fpscr.csr & PPCFPSCRRegister::RoundMaskVal)) != 0) [[unlikely]] return false;
  if (!(a <= 1.0)) [[unlikely]] return false;
  if (a <= 0.5) [[unlikely]] return Small(ctx, base, x, acos != 0);  // (no recorded call)
  const double b = 1.0 - a, r = Series(b * 0.5, __builtin_sqrt(b + b));
  if (acos) [[likely]] {
    if (x > 0.0) [[likely]] return Return(ctx, base, r);
    return Return(ctx, base, (kHalfPi - r) + kHalfPi);
  }
  const double s = (kQuarterPi - r) + kQuarterPi;
  return Return(ctx, base, x > 0.0 ? s : -s);
}

}  // namespace tt::native

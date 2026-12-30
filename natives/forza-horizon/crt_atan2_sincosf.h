// From fh1-nx (github.com/KazekiKitten/fh1-nx at d4ba17eaf, GPL-3.0), app/src/fh1_fisica_nativo2.h and
// app/src/fh1_cull_nativo.h, the parts named here. Reference code of the natives library, not built: see
// natives/README.md. Port 1163 (2026-12-26). Forza Horizon (title 4D5309C9); each address is given for the disc and,
// after the slash, for Title Update 4. The C runtime's atan2, 823F3DF0 / 82423E40 (f1 = y, f2 = x -> f1), and sincosf,
// 82E2D5A8 / 82EEF5B8 (f1 = x, r4 = where the sine goes, r5 = the cosine). The constants are in the code. Checked by
// the port against its recompiled functions: 20,441 and 50,000 arguments, exact. Needs F64Bits, SignBit, AbsBit, NegBit
// (a double's bits) and Ef32 (store a big-endian float).
#pragma once

// 1. Cody-Waite rational atan2 (sub_823F3DF0)
//    Generated: generated/default/pinyon_shift_recomp.92.cpp:223-415
//    Constants from .rdata @ 0x83297160 (bit-exact IEEE-754 double patterns).
// ---------------------------------------------------------------------------
inline double Atan2Exact(double y, double x) {
  const double kPiHalf = F64Bits(0x3FF921FB54442D18ull);
  const double kPi = F64Bits(0x400921FB54442D18ull);
  const double k2MinusSqrt3 = F64Bits(0x3FD126145E9ECD56ull);
  const double kSqrt3 = F64Bits(0x3FFBB67AE8584CAAull);
  const double kP0 = F64Bits(0xC02B60A651061CE2ull);
  const double kP1 = F64Bits(0xC034817FB9E2BCCBull);
  const double kP2 = F64Bits(0xC020FD3F5C8D6A63ull);
  const double kP3 = F64Bits(0xBFEACD7AD9B187BDull);
  const double kQ0 = F64Bits(0x4044887CBCC495A9ull);
  const double kQ1 = F64Bits(0x40558A12040B6DA5ull);
  const double kQ2 = F64Bits(0x404DCA0A320DA3D7ull);
  const double kQ3 = F64Bits(0x402E0C49E14AC710ull);
  static constexpr uint64_t kOffBits[4] = {
      0x0000000000000000ull,
      0x3FE0C152382D7366ull,
      0x3FF921FB54442D18ull,
      0x3FF0C152382D7366ull,
  };

  double r;
  if (x == 0.0) {
    if (y == 0.0) {
      if (!SignBit(x)) {
        return y;
      }
      return SignBit(y) ? NegBit(kPi) : kPi;
    }
    r = kPiHalf;
  } else {
    const double ax = AbsBit(x);
    const double ay = AbsBit(y);
    int idx = 0;
    double num = ay;
    double den = ax;
    if (ay > ax) {
      den = ay;
      num = ax;
      idx = 2;
    }
    double t = num / den;
    if (t > k2MinusSqrt3) {
      idx += 1;
      const double d = kSqrt3 + t;
      t = std::fma(kSqrt3, t, -1.0) / d;
    }
    const double s = t * t;
    double p = std::fma(kP3, s, kP2);
    double q = kQ3 + s;
    p = std::fma(p, s, kP1);
    q = std::fma(q, s, kQ2);
    p = std::fma(p, s, kP0);
    q = std::fma(q, s, kQ1);
    p = p * s;
    q = std::fma(q, s, kQ0);
    p = (p * t) / q;
    r = p + t;
    if (idx > 1) {
      r = NegBit(r);
    }
    r = F64Bits(kOffBits[idx]) + r;
  }

  const double pi_minus_r = kPi - r;
  double res = (x >= 0.0) ? r : pi_minus_r;
  if (SignBit(y)) {
    res = NegBit(res);
  }
  return res;
}

inline void Atan2(PPCContext& ctx, uint8_t* base) {
  if (!PPCFPSCRRegister::FixedMode()) [[unlikely]] {
    __imp__sub_823F3DF0(ctx, base);
    return;
  }
  ctx.f1.f64 = Atan2Exact(ctx.f1.f64, ctx.f2.f64);
}

// ---------------------------------------------------------------------------
// Batch 8A: Bit-exact Cody-Waite sincosf (Base sub_82E2D5A8 / TU4 sub_82EEF5B8)
// ---------------------------------------------------------------------------
inline double DFromBits(uint64_t u) {
  double d;
  std::memcpy(&d, &u, sizeof(d));
  return d;
}
inline uint64_t BitsFromD(double d) {
  uint64_t u;
  std::memcpy(&u, &d, sizeof(u));
  return u;
}

inline void SincosF(PPCContext& ctx, uint8_t* base) {
  const double x = ctx.f1.f64;
  const uint64_t ax_bits = BitsFromD(x) & ~UINT64_C(0x8000000000000000);
  const double ax = DFromBits(ax_bits);
  const double sign = (x >= 0.0) ? 1.0 : -1.0;

  const double kInvPi = DFromBits(UINT64_C(0x3FD45F306DC9C883));
  const double kPiHi  = DFromBits(UINT64_C(0x400921FB54400000));
  const double kPiLo  = DFromBits(UINT64_C(0x3DE0B4611A600000));
  const double kC9    = DFromBits(UINT64_C(0x3CE880FF6993DF95));
  const double kC8    = DFromBits(UINT64_C(0xBD6AE420DC08499C));
  const double kC7    = DFromBits(UINT64_C(0x3DE6123C686AD430));
  const double kC6    = DFromBits(UINT64_C(0xBE5AE6454B5DC0AB));
  const double kC5    = DFromBits(UINT64_C(0x3EC71DE3A524F063));
  const double kC4    = DFromBits(UINT64_C(0xBF2A01A01A013E1A));
  const double kC3    = DFromBits(UINT64_C(0x3F811111111110B0));
  const double kC2    = DFromBits(UINT64_C(0xBFC5555555555555));
  const double kLimit = DFromBits(UINT64_C(0x41AA39DE00000000));
  const double kNan   = DFromBits(UINT64_C(0xFFF8000000000000));

  const double n = double(rex::ppc::fctid(kInvPi * ax));
  const double nh = n - 0.5;
  double us = -std::fma(kPiHi, n, -ax);
  double uc = -std::fma(kPiHi, nh, -ax);
  const int64_t odd = rex::ppc::fctidz(n) & 1;
  us = -std::fma(kPiLo, n, -us);
  uc = -std::fma(kPiLo, nh, -uc);

  const double us2 = us * us;
  const double uc2 = uc * uc;

  double ps = std::fma(kC9, us2, kC8);
  double pc = std::fma(kC9, uc2, kC8);
  ps = std::fma(ps, us2, kC7);
  pc = std::fma(pc, uc2, kC7);
  ps = std::fma(ps, us2, kC6);
  pc = std::fma(pc, uc2, kC6);
  ps = std::fma(ps, us2, kC5);
  pc = std::fma(pc, uc2, kC5);
  ps = std::fma(ps, us2, kC4);
  pc = std::fma(pc, uc2, kC4);
  ps = std::fma(ps, us2, kC3);
  pc = std::fma(pc, uc2, kC3);
  ps = std::fma(ps, us2, kC2);
  pc = std::fma(pc, uc2, kC2);

  double s = (1.0 + ps * us2) * us;
  double c = (1.0 + pc * uc2) * uc;
  if (odd != 0) {
    s = -s;
    c = -c;
  }
  s *= sign;

  const double over = ax - kLimit;
  const double res_c = (over >= 0.0) ? kNan : c;
  double res_s = (over >= 0.0) ? kNan : s;
  if (ax_bits == 0) {
    res_s = x;
  }
  Ef32(base, ctx.r4.u32, float(res_s));
  Ef32(base, ctx.r5.u32, float(res_c));
}

// ---------------------------------------------------------------------------

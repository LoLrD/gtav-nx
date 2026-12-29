// The Flash player's place-object matrix (shared by n_8240BE30.h and n_8240C380.h).
//
// Every object on the game's Flash stage (HUD, menus) holds, besides the matrix it is drawn with, that matrix taken apart, so
// that a script can set _rotation, _xscale, _yscale, _x and _y one at a time. The block (object + 8, 142 bytes):
//      0  float[6]  the matrix drawn: xx xy yx yy tx ty            72  rotation from the timeline (degrees)
//     76  rotation set by a script (0: the timeline's)             80  x, y from the timeline
//     88  xscale, yscale from the timeline (percent)               96  the same set by a script (100, 100: the timeline's)
//    104  x, y added by a script                                  112  float[6]  the skew left when rotation and scale are out
//    141  byte: "changed", 0 when the matrix is up to date
//
// Taking a matrix M apart: turn it back by asin(-yx / |(yx, yy)|) until that angle is below 1e-6 degrees; what is left is a
// scale and a skew (a skew of more than 0.01 is itself turned by half the angle). Putting it together: scale * skew * rotation,
// then the offsets.
//
// What runs: all but one matrix of the recorded matches have yx = 0. The angle is then 0 whatever the rest is, the turn back is the
// identity, and the two matrix products collapse to the four lines of Straight(): no square root, asin, sine or cosine, no
// product. The signs of zeros come out as the full computation's. Anything else takes Turned(), with the C library's asin and
// its sine and cosine written in: those two reduce to one polynomial, evaluated once for both, side by side.
#pragma once
#include <bit>
#include <cmath>

namespace tt::native::swf {

TT_INLINE double Bits(uint64_t v) { return std::bit_cast<double>(v); }
// PowerPC fmadds: a * c + b in double, then rounded to single.
TT_INLINE float Fmadds(float a, float c, float b) { return float(std::fma(double(a), double(c), double(b))); }

struct Matrix {
  float xx, xy, yx, yy, tx, ty;
};

// Constants of the image's read-only data, with their addresses.
constexpr float kPercent = 100.0f;                               // 0x8202D0CC
constexpr float kToRadians = std::bit_cast<float>(0x3C8EFA35u);  // 0x82079FCC
constexpr float kToDegrees = std::bit_cast<float>(0x42652EE0u);  // 0x82079F60
constexpr float kAngleDone = std::bit_cast<float>(0x358637BDu);  // 0x82079F30 (1e-6), its negative at 0x8207A258
constexpr uint32_t kSmall = 0x825D80F0u;                         // 0.01: a percent's share, and the largest skew left alone
constexpr uint32_t kSmallNegative = 0x825D9230u;

// The product as sub_823FE3B0 rounds it.
TT_INLINE Matrix Product(const Matrix& a, const Matrix& b) {
  Matrix r;
  r.xx = Fmadds(a.xx, b.xx, b.yx * a.xy);
  r.xy = Fmadds(b.yy, a.xy, b.xy * a.xx);
  r.yx = Fmadds(a.yy, b.yx, a.yx * b.xx);
  r.yy = Fmadds(b.yy, a.yy, b.xy * a.yx);
  r.tx = Fmadds(a.ty, b.yx, a.tx * b.xx) + b.tx;
  r.ty = Fmadds(b.yy, a.ty, b.xy * a.tx) + b.ty;
  return r;
}

// The C library's asin (sub_82435058) for |x| <= 1; its table is at 0x82001510.
inline double Asin(double x) {
  const double size = std::fabs(x);
  if (size < Bits(0x3E46A09E667F3BCDull)) return x;
  const bool high = size > 0.5;
  const double z = high ? (1.0 - size) * 0.5 : size * size;
  const double s = high ? -2.0 * std::sqrt(z) : size;
  double p = -std::fma(z, Bits(0x3FE64BBDB5E61E65ull), -Bits(0x40244E1764EC3927ull));
  double q = z - Bits(0x4037D2E86EF9861Full);
  q = std::fma(q, z, Bits(0x4062DE7C96591C70ull)), p = std::fma(p, z, -Bits(0x4043D82CA9A6DA9Full));
  q = std::fma(q, z, -Bits(0x4077DDCEFC56A848ull)), p = std::fma(p, z, Bits(0x404C9AA7360AD48Aull));
  q = std::fma(q, z, Bits(0x407A124F101EB843ull)), p = std::fma(p, z, -Bits(0x403B5E55A83A0A62ull));
  q = std::fma(q, z, -Bits(0x406486C03E2B87CCull));
  double r = p * z * s / q + s;
  if (high) r = (Bits(0x3FE921FB54442D18ull) + r) + Bits(0x3FE921FB54442D18ull);
  return x < 0.0 ? -r : r;
}

// The matrix that turns by `degrees` (sub_823FE470): the C library's sine (sub_824343A8) and cosine (sub_82434480), whose
// common table is at 0x825C0AA0. The sine is odd, the cosine is the sine a quarter turn on.
inline Matrix Turn(float degrees) {
  const double angle = double(degrees * kToRadians), size = std::fabs(angle);
  if (size == 0.0) return {1.0f, float(angle), -float(angle), 1.0f, 0.0f, 0.0f};
  constexpr double kPi = std::bit_cast<double>(0x400921FB54400000ull), kPiRest = std::bit_cast<double>(0x3DE0B4611A600000ull);
  const double ahead = size + Bits(0x3FF921FB54442D18ull);
  double ns = std::nearbyint(size * Bits(0x3FD45F306DC9C883ull)), nc = std::nearbyint(ahead * Bits(0x3FD45F306DC9C883ull));
  const bool odd_s = int64_t(ns) & 1, odd_c = int64_t(nc) & 1;
  nc -= 0.5;
  const double rs = -std::fma(kPiRest, ns, std::fma(kPi, ns, -size)), rc = -std::fma(kPiRest, nc, std::fma(kPi, nc, -size));
  const double zs = rs * rs, zc = rc * rc;
  static constexpr uint64_t kTerms[] = {0xBD6AE420DC08499Cull, 0x3DE6123C686AD430ull, 0xBE5AE6454B5DC0ABull, 0x3EC71DE3A524F063ull,
                                        0xBF2A01A01A013E1Aull, 0x3F811111111110B0ull, 0xBFC5555555555555ull, 0x3FF0000000000000ull};
  double ps = Bits(0x3CE880FF6993DF95ull), pc = ps;
  for (const uint64_t term : kTerms) ps = std::fma(ps, zs, Bits(term)), pc = std::fma(pc, zc, Bits(term));
  ps *= rs, pc *= rc;
  if (odd_s) ps = -ps;
  if (odd_c) pc = -pc;
  if (angle < 0.0) ps = -ps;
  const float s = float(ps), c = float(pc);
  return {c, s, -s, c, 0.0f, 0.0f};
}

// An object's block, read for one update.
struct Block {
  uint8_t* p;
  float small;
  TT_INLINE float at(int o) const { return ldf(p + o); }
  TT_INLINE void put(int o, float v) const { stf(p + o, v); }
};

// yx = 0 and yy finite: rotation 0. The timeline's skew xy is at most 0.01.
TT_INLINE void Straight(const Block& o, const Matrix& m, float sx, float sy) {
  const bool own = o.at(96) == kPercent && o.at(100) == kPercent;
  const float kx = (own ? sx : o.at(96)) * o.small, ky = (own ? sy : o.at(100)) * o.small;
  const float skew = m.xy + 0.0f;  // -0 becomes 0, in the first product
  o.put(0, kx + m.yx), o.put(4, skew * kx + 0.0f), o.put(8, ky * m.yx + 0.0f), o.put(12, ky + skew * 0.0f);
  o.put(16, o.at(104) + m.tx), o.put(20, o.at(108) + m.ty);
  o.put(72, 0.0f), o.put(80, m.tx), o.put(84, m.ty), o.put(88, sx), o.put(92, sy);
  o.put(112, 1.0f), o.put(116, m.xy), o.put(120, m.yx), o.put(124, 1.0f);
}

// Any matrix. False, with nothing written, where the original's asin leaves its range (a cosine that rounds above 1): it then works on
// with a NaN and never ends.
[[gnu::noinline, gnu::cold]] inline bool Turned(const Block& o, const uint8_t* negative, const Matrix& placed) {
  Matrix m = placed;
  float rotation = 0.0f, degrees;
  const auto one_over = [](float x, float y) {
    const float length2 = Fmadds(x, x, y * y);
    return length2 == 0.0f ? 0.0f : 1.0f / std::sqrt(length2);
  };
  for (;;) {
    float x = -m.yx, y = m.yy;
    const float f = one_over(x, y);
    y = f * y, x = f * x;
    const float g = one_over(x, y);
    y = g * y, x = g * x;
    const float sine = float(-std::fma(double(y), 0.0, -double(x)));
    if (!(std::fabs(sine) <= 1.0f)) return false;
    degrees = float(Asin(double(sine))) * kToDegrees;
    rotation = rotation + degrees;
    if (degrees <= kAngleDone && degrees >= -kAngleDone) break;
    m = Product(m, Turn(-degrees));
  }
  const float sx = m.xx * kPercent, sy = m.yy * kPercent;
  Matrix skew{1.0f, m.xy, m.yx, 1.0f, o.at(128), o.at(132)};
  const float low = ldf(negative), high = o.small;
  const bool sheared = m.yx < low || m.yx > high || m.xy < low || !(m.xy <= high);
  if (sheared) skew = Product(skew, Turn(rotation * 0.5f));
  const float scripted = o.at(76);
  const bool own = o.at(96) == kPercent && o.at(100) == kPercent;
  const Matrix scale{(own ? sx : o.at(96)) * o.small, 0.0f, 0.0f, (own ? sy : o.at(100)) * o.small, 0.0f, 0.0f};
  const Matrix drawn = Product(scale, Product(skew, Turn(scripted == 0.0f ? rotation : scripted)));
  o.put(0, drawn.xx), o.put(4, drawn.xy), o.put(8, drawn.yx), o.put(12, drawn.yy);
  o.put(16, o.at(104) + placed.tx), o.put(20, o.at(108) + placed.ty);
  o.put(72, rotation), o.put(80, placed.tx), o.put(84, placed.ty), o.put(88, sx), o.put(92, sy);
  o.put(112, skew.xx), o.put(116, skew.xy), o.put(120, skew.yx), o.put(124, skew.yy);
  if (sheared) o.put(128, skew.tx), o.put(132, skew.ty);
  return true;
}

// The object whose block is at guest address `block` takes the matrix m from the timeline.
TT_INLINE bool Place(uint8_t* base, uint32_t block, const Matrix& m) {
  const Block o{at(base, block), ldf(at(base, kSmall))};
  const uint8_t* const negative = at(base, kSmallNegative);
  if (m.yx == 0.0f && std::fabs(m.yy) < INFINITY && o.at(76) == 0.0f && m.xy >= ldf(negative) && m.xy <= o.small) [[likely]]
    Straight(o, m, m.xx * kPercent, m.yy * kPercent);
  else if (!Turned(o, negative, m))
    return false;
  o.p[141] = 0;
  card(base, block, 142);
  return true;
}

}  // namespace tt::native::swf

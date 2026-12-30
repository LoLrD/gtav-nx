// sub_8240C380 - the Flash player runs one "place object" record of a timeline: r3 = the record, r4 = the sprite whose timeline it is.
// Returns nothing (its only caller, sub_8240C5A8, looks the object up again).
//
//   record:  +5  byte: 1 = the matrix has scales, 2 = it has skews     +16 depth   +18 (passed on)   +20 character, 0xFFFF = none
//            +24 int16[]: [xx yy] [xy yx] tx ty, in 1/256 and twips (1/20), or 0      +28 the 8-byte colour transform, or 0
//   object:  +8  its placement block (tt_swf_matrix.h)   +56 colour transform   +166 depth   +175 "placed" flag
//            +180 first child   +184 next sibling, by rising depth
//
// With a character the sprite makes a new object at that depth (its virtual 28, a real call); without one the object already
// there is looked up among the children. Then it takes the record's matrix and colours.
//
// Against the original: the matrix goes from the record's integers to swf::Place in registers (there it is stored on the stack and the
// callee copies it twice more), and Place has the common case, yx = 0, without the asin and the matrix products.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 586 cycles against 99 (17 %).
#pragma once
#include "cpu/hot/natives/tt_swf_matrix.h"

REX_EXTERN(sub_8240BE30);

namespace tt::native {

namespace place_8240C380 {

constexpr float kFixed = 0.00390625f;                           // 0x8202909C: 1 / 256
constexpr float kTwip = std::bit_cast<float>(0x3D4CCCCDu);      // 0x820290A0: 0.05

// A matrix that Place does not take (the original's arithmetic leaves asin's range): the original, with the matrix on the stack.
[[gnu::noinline, gnu::cold]] inline void PlaceByOriginal(PPCContext& ctx, uint8_t* base, uint32_t block, const swf::Matrix& m) {
  const uint32_t sp = ctx.r1.u32;
  uint8_t* const p = at(base, sp - 64);
  stf(p, m.xx), stf(p + 4, m.xy), stf(p + 8, m.yx), stf(p + 12, m.yy), stf(p + 16, m.tx), stf(p + 20, m.ty);
  ctx.r1.u32 = sp - 160;
  ctx.r3.u64 = block, ctx.r4.u64 = sp - 64;
  sub_8240BE30(ctx, base);
  ctx.r1.u32 = sp;
}

[[gnu::noinline]] inline uint32_t Attach(PPCContext& ctx, uint8_t* base, const uint8_t* record, uint32_t sprite, uint32_t character) {
  const uint32_t movie = ld32(at(base, 0x82612C18u)), characters = ld32(at(base, movie + 20));
  const uint32_t target = ld32(at(base, ld32(at(base, sprite)) + 28));
  const uint32_t sp = ctx.r1.u32;
  ctx.r1.u32 = sp - 160;
  ctx.r3.u64 = sprite, ctx.r4.u64 = ld16(record + 16), ctx.r5.u64 = ld16(record + 18);
  ctx.r6.u64 = ld32(at(base, characters + character * 4));
  REX_CALL_INDIRECT_FUNC(target);
  ctx.r1.u32 = sp;
  return ctx.r3.u32;
}

// The child at that depth, or 0. Link and depth are loaded side by side: the walk never waits for the depth's test.
TT_INLINE uint32_t Child(uint8_t* base, uint32_t sprite, uint32_t depth) {
  uint32_t child = ld32(at(base, sprite + 180));
  while (child != 0) {
    const uint8_t* const p = at(base, child);
    const uint32_t next = ld32(p + 184), here = ld16(p + 166);
    if (here >= depth) return here == depth ? child : 0;
    child = next;
  }
  return 0;
}

}  // namespace place_8240C380

inline bool n_8240C380(PPCContext& ctx, uint8_t* base) {
  using namespace place_8240C380;
  const uint8_t* const record = at(base, ctx.r3.u32);
  const uint32_t sprite = ctx.r4.u32, character = ld16(record + 20);
  const uint32_t object = character == 0xFFFFu ? Child(base, sprite, ld16(record + 16)) : Attach(ctx, base, record, sprite, character);
  if (object == 0) return true;  // the original only calls an empty trace function
  uint8_t* const p = at(base, object);
  p[175] = 1;
  if (const uint32_t data = ld32(record + 24); data != 0) {
    ctx.fpscr.disableFlushMode();
    const uint32_t form = record[5];
    const uint8_t* v = at(base, data);
    const auto next = [&v](float unit) {
      const float f = float(int32_t(int16_t(ld16(v)))) * unit;
      v += 2;
      return f;
    };
    swf::Matrix m{1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    if (form & 1) m.xx = next(kFixed), m.yy = next(kFixed);
    if (form & 2) m.xy = next(kFixed), m.yx = next(kFixed);
    m.tx = next(kTwip), m.ty = next(kTwip);
    if (!swf::Place(base, object + 8, m)) [[unlikely]] PlaceByOriginal(ctx, base, object + 8, m);
  }
  if (const uint32_t colours = ld32(record + 28); colours != 0) std::memcpy(p + 56, at(base, colours), 8);
  card(base, object + 56, 120);
  return true;
}

}  // namespace tt::native

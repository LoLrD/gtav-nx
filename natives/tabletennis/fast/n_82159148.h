// sub_82159148 - makes an effect's pass current: its shaders, its render states, its sampler states.
//
//   r3 = the effect's state:                                       r4 = the pass:
//     +0    128 bytes: which vertex shader constants to send          +8   its shaders: +72, +76 -> the vertex, the pixel shader
//     +256  -> the same for the pixel shader's                        +12  its render states: +0 a bit for each it sets (128),
//     +288, +292  how many words of 64 bits of these are in use            +16 count, +20 (offset, value) a state
//     +320  the render states set since the effect began, a bit each  +16  its sampler states: +0 a bit for each (8 x 128),
//     +384  the sampler states (8 x 128 bits)                              +128 count, +132 (sampler, offset, value) a state
//     +532  the current pass, +536 its shaders, +540 the pass before
//     +692  whether to keep +320 and +384 (bits 0 and 1), +700 the device
//
// Other shaders than the pass before had (in every call recorded: there was none before): every constant must be sent again, so
// the words in use are filled with ones and the rest with zeros. Then the two shaders are bound if the device has others, with a
// reference held on the old ones until both are; the states go to the device's setters one by one; and the pass's bits are added
// to the effect's, from which sub_8215A1F0 puts back the defaults at the end.
//
// The renderer's functions are the same calls with the same arguments in the same order as the game's. What is left out is all between
// them: the search for a setter's host function (draw_state.h), the registers handed over and taken back around each (nothing of
// ours lives in a guest register), the reloads of what only this function writes. A pass's three blocks and both shader objects
// lie apart in the heap and are asked for at the start, one hook or more before they are read.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the renderer's functions left out, the mean of four calls 358 cycles against 222 (62 %), of another session 315 against 198
// (63 %).
#pragma once
#include "cpu/hot/natives/draw_state.h"

REX_EXTERN(sub_823581D0);
REX_EXTERN(sub_82358288);
REX_EXTERN(sub_82358430);
REX_EXTERN(sub_82358720);

namespace tt::native {

namespace pass_82159148 {

constexpr uint32_t kVertexShader = 20476, kPixelShader = 12944;  // the device's

using draw::mark_page;

TT_INLINE void AddRef(uint8_t* base, uint32_t object) {
  uint8_t* const count = at(base, object + 4);
  st32(count, ld32(count) + 1);
  mark_page(base, object + 4);
}

// Ones in the first words in use (their number at s + count; two at a time), zeros in the rest of the 128 bytes. The number is one or
// two in this game; it is read again after each store as the game does, which is the way out of the loop.
template <class Bits>
TT_INLINE void AllDirty(uint8_t* base, Bits&& bits, const uint8_t* count) {
  const uint32_t line = bits() & ~127u;
  REX_DCBZ128(line);
  mark_page(base, line);
  if (ld32(count) == 0) [[unlikely]] return;
  const f4 ones = simde_mm_castsi128_ps(simde_mm_set1_epi32(-1));
  uint32_t k = 0;
  do {
    straw(at(base, (bits() + 8 * k) & ~15u), ones);
    k += 2;
  } while (k < ld32(count));
}

}  // namespace pass_82159148

inline bool n_82159148(PPCContext& ctx, uint8_t* base) {
  using namespace pass_82159148;
  using namespace draw;
  const uint32_t state = ctx.r3.u32, pass = ctx.r4.u32, r1 = ctx.r1.u32;
  uint8_t* const s = at(base, state);
  uint8_t* const p = at(base, pass);
  const uint32_t shaders = ld32(p + 8), render = ld32(p + 12), samplers = ld32(p + 16), before = ld32(s + 540);
  const uint8_t* const sh = at(base, shaders);
  const uint8_t* const rs = at(base, render);
  const uint8_t* const ss = at(base, samplers);
  prefetch(sh + 72), prefetch(rs), prefetch(ss + 128);

  if (before == 0 || (shaders != 0 && shaders != ld32(at(base, before + 8)))) [[likely]] {
    AllDirty(base, [&] { return state; }, s + 288);
    if (ld32(at(base, 0x825C1F90u)) == 0 || ld32(s + 696) == 0) [[likely]]
      AllDirty(base, [&] { return ld32(s + 256); }, s + 292);
  }

  const uint32_t device = ld32(s + 700);
  uint8_t* const d = at(base, device);
  ctx.r1.u64 = r1 - 176;
  st32(at(base, r1 + 20), state), st32(at(base, r1 + 28), pass);  // its arguments' places in the caller's frame

  const uint32_t vertex0 = ld32(d + kVertexShader);
  if (vertex0 != 0) [[likely]] AddRef(base, vertex0);
  const uint32_t vertex = ld32(at(base, ld32(sh + 72)));
  if (vertex != vertex0) {
    if (vertex != 0) [[likely]] AddRef(base, vertex);
    if (vertex0 != 0) [[likely]] {
      ctx.r3.u64 = vertex0;
      sub_82358288(ctx, base);
    }
    st32(d + kVertexShader, vertex), mark_page(base, device + kVertexShader);
    ctx.r3.u64 = device, ctx.r4.u64 = vertex;
    sub_82358720(ctx, base);
  }
  const uint32_t pixel0 = ld32(d + kPixelShader);
  if (pixel0 != 0) [[likely]] AddRef(base, pixel0);
  const uint32_t pixel = ld32(at(base, ld32(sh + 76)));
  if (pixel != pixel0) {
    ctx.r3.u64 = device, ctx.r4.u64 = pixel;
    sub_82358430(ctx, base);
  }
  if (vertex0 != 0) [[likely]] {
    ctx.r3.u64 = vertex0;
    sub_82358288(ctx, base);
  }
  if (pixel0 != 0) [[likely]] {
    ctx.r3.u64 = pixel0;
    sub_823581D0(ctx, base);
  }

  for (uint32_t k = 0; k < ld32(rs + 16); ++k) {
    const uint64_t one = ld64(rs + 20 + 8 * k);
    SetRender(ctx, base, device, d, uint32_t(one >> 32), uint32_t(one));
  }
  for (uint32_t k = 0; k < ld32(ss + 128); ++k) {
    const uint64_t one = ld64(ss + 132 + 8 * k);
    SetSampler(ctx, base, device, d, uint32_t(one >> 48), uint32_t(one >> 32) & 0xFFFFu, uint32_t(one));
  }
  ctx.r1.u64 = r1;

  if ((ld32(s + 692) & 3u) != 0) {
    uint8_t* const to = at(base, state & ~15u);
    const uint8_t* const from = at(base, samplers & ~15u);
    straw(to + 320, bor(ldraw(to + 320), ldraw(at(base, render & ~15u))));
    for (uint32_t k = 0; k < 128; k += 16) straw(to + 384 + k, bor(ldraw(to + 384 + k), ldraw(from + k)));
  }
  st32(s + 532, pass), st32(s + 536, shaders);
  mark_page(base, state + 320), mark_page(base, state + 536);
  return true;
}

}  // namespace tt::native

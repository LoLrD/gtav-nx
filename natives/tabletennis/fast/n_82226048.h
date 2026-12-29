// sub_82226048 - the renderer's states at the start of a way of drawing: every render and sampler state is set anew, and the defaults
// that an effect goes back to when it ends (sub_8215A1F0, n_8215A1F0.h) are chosen.
//
//   r3 = the way of drawing: negative, 0 (nearly every call recorded) to 18.
//
//   0x825D90C0  the states asked for, 22 words    0x825FBFB8  the same, to be sent    0x825FBF60  as the device has them
//   0x825D9118  the textures asked for, 8 x 3     0x825FBF00  the same, to be sent    0x825FBE98  as the device has them
//   0x825FBEFC, 0x825FBE94  a bit for each state, four for each texture: to be sent
//   0x825C1FB0  the render states' defaults, 87 of (offset, value)    0x825C2268  the sampler states', 20 of (-, offset, value)
//
//   1. Ten of the states and the first of each texture's words are asked for; then "everything is different" (sub_82154628): the
//      asked-for goes into "to be sent", its complement into "as the device has them", every bit is set, and all is sent
//      (sub_8215B638).
//   2. Nine states of each of the 16 samplers are set at the device (sub_82225F08): 144 calls of the renderer.
//   3. For some ways the constants' texture is bound (sub_8215AAC8).
//   4. Eleven render and nine sampler defaults are written.
//
// What is different here:
//   1. The game first compares each state asked for with the device's and sets or clears its bit, one by one, and does the same for
//      the textures: all of it overwritten, before anything reads it, by "everything is different". Only that is left, on vectors.
//   2. A call of the renderer is direct (draw_state.h): the setter for a known state is known, the device's entry is only compared
//      with it. The game searches 144 times for the host function of a guest address.
//   4. The game looks for each of the 20 states in its table from the front (a thousand instructions). Their places never change:
//      all the keys are compared at once, and the values go where they belong. Should a key ever be another, it searches.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// without what both call (sub_8215AD30, sub_8215B638) 1,955 cycles against 847 (43 %), in other calls 1,918 against 800.
//
// It never declines and returns nothing.
#pragma once
#include "cpu/hot/natives/draw_state.h"

REX_EXTERN(sub_8215AAC8);
REX_EXTERN(sub_8215B638);

namespace tt::native {

namespace start_82226048 {

using draw::mark_page;

// Four words as they lie in memory.
TT_INLINE f4 words(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  return simde_mm_castsi128_ps(simde_mm_setr_epi32(int(__builtin_bswap32(a)), int(__builtin_bswap32(b)), int(__builtin_bswap32(c)), int(__builtin_bswap32(d))));
}
constexpr uint32_t kAll = ~0u;

// The word that says how far textures are looked at (a sampler state, one float for all): one of two, by a switch of the game's.
TT_INLINE uint32_t Bias(uint8_t* base) {
  const uint32_t from = *at(base, 0x826168C2u) != 0 ? 0x825D598Cu : 0x8202D0C4u;
  return std::bit_cast<uint32_t>(rex::ppc::DoubleToSingleAnyMode(rex::ppc::SingleToDoubleAnyMode(ld32(at(base, from)))));
}

// A sampler's state at the device the game draws with now.
template <uint32_t Offset>
TT_INLINE void Set(PPCContext& ctx, uint8_t* base, uint32_t sampler, uint32_t value) {
  const uint32_t device = ld32(at(base, 0x825FBD68u));
  draw::SetSampler(ctx, base, device, at(base, device), sampler, Offset, value);
}

// The defaults that this way of drawing asks for: render(place, offset, value), sampler(place, offset, value).
struct Chosen {
  uint32_t fill, blend, mask, cull, bias;
};
template <class Render, class Sampler>
TT_INLINE void Defaults(const Chosen& c, Render&& render, Sampler&& sampler) {
  render(10, 60, c.fill), render(35, 80, 0), render(4, 72, 6), render(5, 76, 7), render(3, 96, 0), render(8, 100, 0);
  render(7, 44, c.blend), render(0, 40, 1), render(2, 48, 1), render(34, 212, c.mask), render(6, 56, c.cull);
  sampler(6, 24, 0), sampler(4, 16, 4), sampler(5, 20, 4), sampler(9, 36, 2), sampler(0, 0, 0), sampler(1, 4, 0), sampler(2, 8, 0);
  sampler(7, 28, c.bias), sampler(14, 56, 3);
}
// Whether each of them is at its place.
TT_INLINE bool Known(const uint8_t* renders, const uint8_t* samplers) {
  const auto r = [&](uint32_t place, uint32_t a, uint32_t b) { return bxor(ldraw(renders + 8 * place), words(a, 0, b, 0)); };
  const auto s = [&](uint32_t place, uint32_t a, uint32_t b) { return bxor(ldraw(samplers + 8 * place), words(a, 0, b, 0)); };
  const f4 x = bor(bor(bor(r(0, 40, 52), r(2, 48, 96)), bor(r(4, 72, 76), r(6, 56, 44))), bor(bor(r(8, 100, 104), r(9, 104, 60)), r(34, 212, 80)));
  const f4 y = bor(bor(bor(s(0, 0, 4), s(2, 8, 12)), bor(s(4, 16, 20), s(6, 24, 28))), bor(s(8, 32, 36), s(13, 52, 56)));
  return !draw::any_bit(bor(band(x, words(kAll, 0, kAll, 0)), band(y, words(0xFFFF, 0, 0xFFFF, 0))));
}
[[gnu::noinline, gnu::cold]] inline void SearchDefaults(uint8_t* base, const Chosen& c) {
  const auto put = [&](uint32_t table, uint32_t n, uint32_t bits, uint32_t offset, uint32_t value) {
    for (uint32_t i = 0; i < n; ++i)
      if ((ld32(at(base, table + 8 * i)) & bits) == offset) {
        st32(at(base, table + 8 * i + 4), value), mark_page(base, table + 8 * i + 4);
        return;
      }
  };
  Defaults(c, [&](uint32_t, uint32_t offset, uint32_t value) { put(draw::kRenderDefaults, 87, kAll, offset, value); },
           [&](uint32_t, uint32_t offset, uint32_t value) { put(draw::kSamplerDefaults, 20, 0xFFFF, offset, value); });
}

// 1. All states and textures are to be sent.
TT_INLINE void AskForAll(uint8_t* base, int32_t way) {
  const uint32_t w0 = way < 0 ? 1 : uint32_t(way - 13) <= 1 ? 0 : 2;
  const uint32_t w9 = way < 0 || (way >= 4 && way < 17) ? 15 : 7;
  const uint32_t w12 = uint32_t(way - 1) > 15 ? 0 : 1;
  uint8_t* const asked = at(base, 0x825D90C0u);
  uint8_t* const send = at(base, 0x825FBFB8u);
  uint8_t* const has = at(base, 0x825FBF60u);
  const f4 ones = words(kAll, kAll, kAll, kAll);
  const auto state = [&](uint32_t k, f4 mask, f4 value) {
    const f4 v = sel(mask, value, ldraw(asked + 4 * k));
    straw(send + 4 * k, v), straw(has + 4 * k, bxor(v, ones));
  };
  state(0, words(kAll, kAll, 0, kAll), words(w0, 2, 0, 0));
  state(4, words(0, kAll, kAll, kAll), words(0, 0, 3, 1));
  state(8, words(0, kAll, kAll, 0), words(0, w9, 0, 0));
  state(12, words(kAll, 0, 0, 0), words(w12, 0, 0, 0));
  state(16, words(0, 0, 0, kAll), words(0, 0, 0, 1));
  st32(send + 80, ld32(asked + 80)), st32(has + 80, ~ld32(asked + 80));
  st32(send + 84, ld32(asked + 84)), st32(has + 84, ~ld32(asked + 84));

  const uint32_t texture = ld32(at(base, 0x825FBE00u));
  const f4 t = words(texture, texture, texture, texture);
  uint8_t* const textures = at(base, 0x825D9118u);
  uint8_t* const send_t = at(base, 0x825FBF00u);
  uint8_t* const has_t = at(base, 0x825FBE98u);
  const auto three = [&](uint32_t k, f4 mask) {
    const f4 v = sel(mask, t, ldraw(textures + k));
    straw(send_t + k, v), straw(has_t + k, bxor(v, ones));
  };
  three(0, words(kAll, 0, 0, kAll)), three(16, words(0, 0, kAll, 0)), three(32, words(0, kAll, 0, 0));
  three(48, words(kAll, 0, 0, kAll)), three(64, words(0, 0, kAll, 0)), three(80, words(0, kAll, 0, 0));
  for (uint32_t k = 0; k < 96; k += 12) st32(textures + k, texture);

  st32(asked - 4, 2);
  st32(asked, w0), st32(asked + 4, 2), st32(asked + 12, 0), st32(asked + 20, 0), st32(asked + 24, 3), st32(asked + 28, 1);
  st32(asked + 36, w9), st32(asked + 40, 0), st32(asked + 48, w12), st32(asked + 76, 1);
  st32(at(base, 0x825FC018u), 1), st32(at(base, 0x825FBEFCu), kAll), st32(at(base, 0x825FBE94u), kAll);
  mark_page(base, 0x825D90C0u), mark_page(base, 0x825FBE94u), mark_page(base, 0x825FC018u);
}

}  // namespace start_82226048

inline bool n_82226048(PPCContext& ctx, uint8_t* base) {
  using namespace start_82226048;
  const int32_t way = ctx.r3.s32;
  const uint32_t r1 = ctx.r1.u32;
  ctx.r1.u64 = r1 - 144;

  AskForAll(base, way);
  sub_8215B638(ctx, base);

  for (uint32_t sampler = 0; sampler < 16; ++sampler) {
    const uint32_t bias = Bias(base);
    Set<24>(ctx, base, sampler, 0);
    Set<16>(ctx, base, sampler, 4);
    Set<20>(ctx, base, sampler, 4);
    Set<36>(ctx, base, sampler, 2);
    Set<0>(ctx, base, sampler, 0);
    Set<4>(ctx, base, sampler, 0);
    Set<8>(ctx, base, sampler, 0);
    Set<28>(ctx, base, sampler, bias);
    Set<56>(ctx, base, sampler, 3);
  }

  if (way == 0 || way == 17 || way == 18) {
    const uint8_t* const p = at(base, ld32(at(base, ld32(at(base, 0x826167A8u)) + 8)));
    const uint32_t place = ld32(p + 1028);
    if (place != 0) {
      ctx.r3.u64 = place, ctx.r4.u64 = ld32(p + (way == 18 ? 980 : 976));
      sub_8215AAC8(ctx, base);
    }
  }
  ctx.r1.u64 = r1;

  const Chosen c = {.fill = way > 0 && way < 17 ? 1u : 0u,
                    .blend = ld32(at(base, 0x825D9198u)) == 0x1A220197u ? 6u : 3u,
                    .mask = way < 0 || (way >= 4 && way < 17) ? 15u : 7u,
                    .cull = way < 0 ? 6u : uint32_t(way - 13) <= 1 ? 0u : 2u,
                    .bias = Bias(base)};
  uint8_t* const renders = at(base, draw::kRenderDefaults);
  uint8_t* const samplers = at(base, draw::kSamplerDefaults);
  if (Known(renders, samplers)) [[likely]] {
    Defaults(c, [&](uint32_t place, uint32_t, uint32_t value) { st32(renders + 8 * place + 4, value); },
             [&](uint32_t place, uint32_t, uint32_t value) { st32(samplers + 8 * place + 4, value); });
    mark_page(base, draw::kRenderDefaults), mark_page(base, draw::kSamplerDefaults);
  } else {
    SearchDefaults(base, c);
  }
  return true;
}

}  // namespace tt::native

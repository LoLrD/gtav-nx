// sub_8244A540 - D3DX effects: a pass's changed parameters go to the device (r3 = the effect; nothing is returned).
//
// An effect has parameters of its own and parameters that all effects share (the pool), each kind in groups of 64. A pass keeps,
// for each kind and each of eight classes, a mask of the parameters it uses, one bit a parameter, the first in the highest bit; the
// effect keeps the same bits for what has changed. For every parameter in both, in the order of the masks:
//     class 0, 1  float registers of the vertex / pixel shader: 1 to 4 registers copied into the device's constants, and
//                 one bit for every 4 registers set in the device's 64-bit "to be sent" word of that shader
//     class 2, 3  int constants: (int(x), the pass's own y, z, w)      class 4, 5  bools      class 6, 7  textures
//                 (these three through the renderer's functions)
// At the end the changed bits are cleared: a cache line of the effect and one of the pool.
//
// Effect: +0 changed bits (own), +256 -> changed bits (pool), +264 parameter table (own), +268 -> -> the pool's, +288 / +292 groups
//   (own / pool), +296 values (own), +300 -> -> the pool's, +536 -> the pass, +700 -> the device. +696 and a global, both set: the
//   pool's part comes from another pass (0x825F7C2C).
// Pass: +0 eight pointers to masks (own), +32 eight (pool), +64 / +68 -> records (own / pool), +80 -> the int constants' rows.
// Record of a parameter (16 bytes): its index << 18; the vertex shader's word, the pixel shader's word: bits 0-9 float register, 10-11
//   registers - 1, 12-19 int register, 20-21 ints - 1, 22-29 sampler, 30-31 bools - 1; then a byte each: the row of the
//   int constant (pixel, vertex), the bool register (pixel, vertex).
// Parameter table: 8 bytes each, the last halfword is the value's slot (16 bytes a slot).
//
// What the game does with it (72 calls recorded in two sessions): 40 find nothing at all to do, most of them for a pass
// without parameters; 10 set one or two textures and nothing else; 22 copy 1 to 36 float parameters (nearly all of one
// register) and set 0 to 7 textures. Ints, bools, vertex textures and the other pass never occur. So:
//   - The question "anything?" comes first, for all sixteen classes at once: a pass and its masks are one block of memory (the
//     effect's loader lays them out behind the pass's header), so the masks are read from where they must be, as vectors, while the
//     sixteen pointers are checked, not followed: no load waits for another one.
//   - One branch a parameter for the register count, no walk over runs of bits, no second read of what cannot change; the
//     device's "to be sent" words are collected in registers and written once, and so are the store cards.
//   - The textures come after all floats: the renderer's SetTexture touches neither the constants nor those two words, and the
//     calls keep their order among themselves.
// Any other group count, layout, class or pass: AnyPass, the same thing in the game's order, one class after the other.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the mean of four calls 1,247 cycles against 367 (29 %), of another session 428 against 128 (30 %).
#pragma once

REX_EXTERN(sub_82358080);  // D3DDevice_SetVertexShaderConstantB(device, first, data, count)
REX_EXTERN(sub_823580D8);  // D3DDevice_SetPixelShaderConstantB
REX_EXTERN(sub_82358130);  // D3DDevice_SetVertexShaderConstantI
REX_EXTERN(sub_82358180);  // D3DDevice_SetPixelShaderConstantI
REX_EXTERN(sub_8235AE20);  // D3DDevice_SetTexture(device, sampler, texture)

namespace tt::native {

namespace effect_8244A540 {

constexpr uint64_t kFirst = 1ull << 63;      // a mask's first parameter; a "to be sent" word's first four registers
constexpr uint32_t kVertex = 1920u;          // the device's float constants: 256 registers of the vertex shader,
constexpr uint32_t kPixel = kVertex + 4096u; // then the pixel shader's
constexpr uint32_t kToSend = 16u;            // the two "to be sent" words, vertex and pixel
constexpr uint32_t kMasks = 88u;             // the first mask in a pass that is one block
constexpr uint32_t kFrame = 448u;            // the original's stack frame

TT_INLINE uint64_t raw64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}
TT_INLINE uint32_t raw32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
TT_INLINE void straw64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }
TT_INLINE uint64_t ld64(const uint8_t* p) { return __builtin_bswap64(raw64(p)); }
TT_INLINE i4 bitsat(const uint8_t* p) { return simde_mm_castps_si128(ldraw(p)); }
TT_INLINE i4 words(const uint8_t* p) { return simde_mm_castps_si128(ld(p)); }
TT_INLINE i4 plus(i4 a, i4 b) { return simde_mm_add_epi32(a, b); }
TT_INLINE i4 both(i4 a, i4 b) { return simde_mm_and_si128(a, b); }
template <class... T>
TT_INLINE i4 any(i4 a, T... rest) {
  if constexpr (sizeof...(rest) == 0)
    return a;
  else
    return simde_mm_or_si128(a, any(rest...));
}
TT_INLINE bool nonzero(i4 v) {
#if defined(__aarch64__)
  const uint32x4_t u = vreinterpretq_u32_s64(simde__m128i_to_neon_i64(v));
  return vgetq_lane_u64(vreinterpretq_u64_u32(vpmaxq_u32(u, u)), 0) != 0;
#else
  return !simde_mm_testz_si128(v, v);
#endif
}

// A pointer that is calculated here, on its own: `add x, x, x, lsl #n` runs on a pipe nothing else in these loops uses, while the
// same sum inside a load or a store takes one of the two integer pipes, which are what the loops wait for.
template <class T>
TT_INLINE T* here(T* p) {
#if defined(__aarch64__)
  __asm__("" : "+r"(p));
#endif
  return p;
}

// The slot of a record's parameter: halfword 3 of its line in the parameter table.
TT_INLINE size_t Slot(const uint8_t* record, const uint8_t* table) {
  uint16_t slot;
  std::memcpy(&slot, here(table + size_t(ld16(record) & 0xFFFCu) * 2) + 6, 2);
  return __builtin_bswap16(slot);
}

// The store card of the page at ea. (card() asks whether a range ends on another page, and leaves out the pages that the renderer
// never looks at; the original marks the changed bits' pages although they are among those.)
[[gnu::noinline, gnu::cold]] inline void MarkPage(uint8_t* base, uint32_t ea) { rex::memory::MarkStoreCardsAt(base, ea, 1); }
TT_INLINE void mark(uint8_t* base, uint32_t ea) {
  if (base[ea >> 12]) [[unlikely]] MarkPage(base, ea);
}

// The end of every call: the changed bits, a line of 128 bytes of the effect and one of the pool, are none.
TT_INLINE bool Done(uint8_t* base, uint32_t effect, uint32_t pool) {
  mark(base, effect), mark(base, pool);
  uint8_t* const a = at(base, effect & ~127u);
  uint8_t* const b = at(base, pool & ~127u);
#if defined(__aarch64__) && !defined(REX_DCBZ_MEMSET)
  if (rex::ppc::Zva64Ok()) [[likely]] {  // one question for both lines
    for (uint8_t* p : {a, a + 64, b, b + 64}) __asm__("dc zva, %1" : "=m"(*reinterpret_cast<char(*)[64]>(p)) : "r"(p));
    return true;
  }
#endif
  std::memset(a, 0, 128), std::memset(b, 0, 128);
  return true;
}

// Everything, for what the fast way does not know: class by class, group by group.
[[gnu::noinline, gnu::cold]] inline bool AnyPass(PPCContext& ctx, uint8_t* base) {
  const uint32_t effect = ctx.r3.u32, r1 = ctx.r1.u32, frame = r1 - kFrame;
  const uint8_t* const fx = at(base, effect);
  const uint32_t device = ld32(fx + 700), pool = ld32(fx + 256);
  uint32_t pass = ld32(fx + 536);
  uint32_t changed = effect, table = ld32(fx + 264), values = ld32(fx + 296), groups = ld32(fx + 288);
  ctx.r1.u64 = frame;
  for (uint32_t kind = 0; kind < 2; ++kind) {
    if (kind == 1) {
      changed = pool, table = ld32(at(base, ld32(fx + 268))), values = ld32(at(base, ld32(fx + 300))), groups = ld32(fx + 292);
      if (ld32(fx + 696) && ld32(at(base, 0x825C1F90u))) pass = ld32(at(base, 0x825F7C2Cu));
    }
    if (groups == 0) continue;
    const uint8_t* const p = at(base, pass);
    const uint32_t records = ld32(p + 64 + 4 * kind);
    for (uint32_t c = 0; c < 8; ++c) {
      const uint32_t masks = ld32(p + 32 * kind + 4 * c);
      const bool pixel = (c & 1) != 0;
      for (uint32_t g = 0; g < groups; ++g) {
        uint64_t mask = ld64(at(base, masks + 8 * g)) & ld64(at(base, changed + 8 * g));
        while (mask) {
          const int n = __builtin_clzll(mask);
          mask &= ~(kFirst >> n);
          const uint8_t* const record = at(base, records + g * 1024u + uint32_t(n) * 16u);
          const uint32_t word = ld32(record + (pixel ? 8 : 4));
          const uint32_t value = values + (ld32(at(base, table + ((ld32(record) >> 18) << 3) + 4)) & 0xFFFFu) * 16u;
          const uint8_t* const from = at(base, value & ~15u);
          ctx.r3.u64 = device;
          switch (c >> 1) {
            case 0: {
              const uint32_t first = word & 0x3FFu, more = (word >> 10) & 3u;
              const uint32_t to = ((device + (pixel ? kPixel : kVertex)) & ~15u) + first * 16u, send = device + kToSend + (pixel ? 8u : 0u);
              for (uint32_t k = 0; k <= more; ++k) straw(at(base, to + 16 * k), ldraw(at(base, (value & ~15u) + 16 * k)));
              // (A register past 255 has no bit, or that of another one: as the original's 64-bit shifts leave it.)
              uint64_t bits = uint64_t(int64_t(kFirst) >> (((first & 3u) + more) >> 2)) >> ((first >> 2) & 63u);
              if (first & 0x100u) bits = 0;
              straw64(at(base, send), raw64(at(base, send)) | __builtin_bswap64(bits));
              card(base, to, 16u * more + 16u), card(base, send, 8u);
              break;
            }
            case 1: {
              const uint32_t data = frame + 160u;
              uint8_t* const to = at(base, data & ~15u);
              straw(to, ldraw(at(base, (ld32(p + 80) + record[pixel ? 12 : 13] * 16u) & ~15u)));
              st32(to, uint32_t(simde_mm_cvtsi128_si32(rex::ppc::simde_mm_vctsxs(ld(from)))));
              ctx.r4.u64 = (word >> 12) & 0xFFu, ctx.r5.u64 = data, ctx.r6.u64 = ((word >> 20) & 3u) + 1u;
              if (pixel) sub_82358180(ctx, base); else sub_82358130(ctx, base);
              break;
            }
            case 2: {
              const uint32_t data = frame + 256u;
              st(at(base, data & ~15u), simde_mm_castsi128_ps(rex::ppc::simde_mm_vctuxs(ld(from))));
              ctx.r4.u64 = record[pixel ? 14 : 15], ctx.r5.u64 = data, ctx.r6.u64 = (word >> 30) + 1u;
              if (pixel) sub_823580D8(ctx, base); else sub_82358080(ctx, base);
              break;
            }
            default:
              ctx.r4.u64 = (word >> 22) & 0xFFu, ctx.r5.u64 = ld32(at(base, value));
              sub_8235AE20(ctx, base);
          }
        }
      }
    }
  }
  ctx.r1.u64 = r1;
  return Done(base, effect, pool);
}

// ---- a pass in one block ---------------------------------------------------------------------------------------------

// A kind's records, parameter table and values. Safe: all of it below 0x80000000, where every such pointer is; an address
// calculated on the host then cannot pass the end of the guest's 32 bits (AnyPass calculates in 32 bits).
struct Tables {
  uint32_t records, table, values;  // as they stand in memory
  TT_INLINE Tables(uint8_t* base, const uint8_t* fx, const uint8_t* pass, bool pool)
      : records(raw32(pass + (pool ? 68 : 64))),
        table(raw32(pool ? at(base, ld32(fx + 268)) : fx + 264)),
        values(raw32(pool ? at(base, ld32(fx + 300)) : fx + 296)) {}
  TT_INLINE bool Safe() const { return ((records | table | values) & 0x80u) == 0; }
};
TT_INLINE const uint8_t* host(uint8_t* base, uint32_t word) { return at(base, __builtin_bswap32(word)); }

// Class c of a kind: groups * 8 bytes, the kinds one behind the other.
TT_INLINE const uint8_t* OwnMasks(const uint8_t* pass, uint32_t own, uint32_t c) { return pass + kMasks + 8 * c * own; }
TT_INLINE const uint8_t* PoolMasks(const uint8_t* pass, uint32_t own, uint32_t pool, uint32_t c) { return pass + kMasks + 64 * own + 8 * c * pool; }

// The textures of one mask (not empty).
[[gnu::noinline]] inline bool Bind(PPCContext& ctx, uint8_t* base, uint32_t device, uint64_t mask, const uint8_t* records, const uint8_t* table,
                                   const uint8_t* values) {
  const uint32_t r1 = ctx.r1.u32;
  ctx.r1.u64 = r1 - kFrame;
  do {
    const size_t n = size_t(__builtin_clzll(mask));
    mask &= ~(kFirst >> n);
    const uint8_t* const record = here(records + n * 16);
    ctx.r3.u64 = device;
    ctx.r4.u64 = (ld32(record + 8) >> 22) & 0xFFu;
    ctx.r5.u64 = ld32(here(values + Slot(record, table) * 16));
    sub_8235AE20(ctx, base);
  } while (mask);
  ctx.r1.u64 = r1;
  return true;
}

// Textures of the pool, or of the effect's second group.
[[gnu::noinline]] inline bool PoolTextures(PPCContext& ctx, uint8_t* base, const uint8_t* fx, const uint8_t* pass, uint32_t own, uint32_t pool) {
  const Tables o(base, fx, pass, false), s(base, fx, pass, true);
  if (!o.Safe() || !s.Safe()) [[unlikely]] return AnyPass(ctx, base);
  const uint32_t effect = ctx.r3.u32, pool_ea = ld32(fx + 256), device = ld32(fx + 700);
  for (uint32_t g = 0; g < own; ++g)
    if (const uint64_t mask = raw64(OwnMasks(pass, own, 7) + 8 * g) & raw64(fx + 8 * g))
      Bind(ctx, base, device, __builtin_bswap64(mask), host(base, o.records) + 1024 * g, host(base, o.table), host(base, o.values));
  for (uint32_t g = 0; g < pool; ++g)
    if (const uint64_t mask = raw64(PoolMasks(pass, own, pool, 7) + 8 * g) & raw64(at(base, pool_ea) + 8 * g))
      Bind(ctx, base, device, __builtin_bswap64(mask), host(base, s.records) + 1024 * g, host(base, s.table), host(base, s.values));
  return Done(base, effect, pool_ea);
}

// The pass's textures (there is at least one) and the end of the call: nearly always the effect's own ones, one group.
[[gnu::noinline]] inline bool Textures(PPCContext& ctx, uint8_t* base, const uint8_t* fx, const uint8_t* pass, uint32_t own, uint32_t pool) {
  const uint32_t pool_ea = ld32(fx + 256);
  const uint8_t* const changed = at(base, pool_ea);
  const uint8_t* const mine = OwnMasks(pass, own, 7);
  const uint8_t* const pools = PoolMasks(pass, own, pool, 7);
  const uint64_t mask = raw64(mine) & raw64(fx);
  uint64_t rest = raw64(pools) & raw64(changed);
  if (pool == 2) rest |= raw64(pools + 8) & raw64(changed + 8);
  if (own == 2) rest |= raw64(mine + 8) & raw64(fx + 8);
  if (rest) [[unlikely]] return PoolTextures(ctx, base, fx, pass, own, pool);
  const Tables t(base, fx, pass, false);
  if (!t.Safe()) [[unlikely]] return AnyPass(ctx, base);
  Done(base, ctx.r3.u32, pool_ea);
  return Bind(ctx, base, ld32(fx + 700), __builtin_bswap64(mask), host(base, t.records), host(base, t.table), host(base, t.values));
}

// The float parameters of one mask, kWord the shader's word in the record: values to registers, and their "to be sent" bits.
// kAll: a parameter that reaches past the shader's 256 registers (no such effect is known); see Floats.
constexpr uint64_t kAll = ~0ull;
template <uint32_t kWord>
TT_INLINE uint64_t Copy(uint64_t mask, const uint8_t* records, const uint8_t* table, const uint8_t* values, uint8_t* registers, uint64_t send) {
  while (mask) {
    const size_t n = size_t(__builtin_clzll(mask));
    mask &= ~(kFirst >> n);
    const uint8_t* const record = here(records + n * 16);
    uint16_t word;  // the shader's word, its lower half as it stands in memory: 8-15 the register, 2-3 the registers - 1
    std::memcpy(&word, record + kWord + 2, 2);
    const uint8_t* const from = here(values + Slot(record, table) * 16);
    uint8_t* const to = here(registers + size_t(word >> 8) * 16);
    if ((word & 0xFu) == 0) [[likely]] {
      straw(to, ldraw(from));
      send |= kFirst >> (word >> 10);
      continue;
    }
    // Several registers (a matrix: four) may reach into the next four's bit.
    const uint32_t more = (word >> 2) & 3u;
    if ((word & 3u) || (word >> 8) + more > 255u) [[unlikely]] return kAll;
    send |= uint64_t(int64_t(kFirst) >> ((((word >> 8) & 3u) + more) >> 2)) >> (word >> 10);
    if (more == 3) [[likely]] {
      const f4 v0 = ldraw(from), v1 = ldraw(from + 16), v2 = ldraw(from + 32), v3 = ldraw(from + 48);
      straw(to, v0), straw(to + 16, v1), straw(to + 32, v2), straw(to + 48, v3);
    } else {
      straw(to, ldraw(from)), straw(to + 16, ldraw(from + 16));
      if (more == 2) straw(to + 32, ldraw(from + 32));
    }
  }
  return send;
}

// The float parameters of one kind, all its groups, both shaders.
struct Sent {
  uint64_t vertex, pixel;
};
[[gnu::noinline]] inline Sent CopyKind(const uint8_t* masks, const uint8_t* changed, uint32_t groups, const uint8_t* records,
                                       const uint8_t* table, const uint8_t* values, uint8_t* registers) {
  Sent sent{0, 0};
  const uint8_t* const pixel_masks = masks + 8 * groups;
  uint8_t* const pixel_registers = here(registers + 4096);
  for (uint32_t g = 0;;) {
    const uint64_t c = raw64(changed + 8 * g);
    sent.vertex = Copy<4>(__builtin_bswap64(raw64(masks + 8 * g) & c), records, table, values, registers, sent.vertex);
    sent.pixel = Copy<8>(__builtin_bswap64(raw64(pixel_masks + 8 * g) & c), records, table, values, pixel_registers, sent.pixel);
    if (++g == groups) return sent;
    records += 1024;
  }
}

// The float parameters of both kinds, then the textures, if there are any, and the end of the call.
[[gnu::noinline]] inline bool Floats(PPCContext& ctx, uint8_t* base, const uint8_t* fx, const uint8_t* pass, uint32_t own, uint32_t pool,
                                     bool textures) {
  const Tables o(base, fx, pass, false), s(base, fx, pass, true);
  if (!o.Safe() || !s.Safe()) [[unlikely]] return AnyPass(ctx, base);
  const uint32_t device = ld32(fx + 700), pool_ea = ld32(fx + 256);
  uint8_t* const registers = at(base, (device + kVertex) & ~15u);
  const uint8_t* const from = at(base, __builtin_bswap32(o.values) & ~15u);
  const uint8_t* const pool_from = at(base, __builtin_bswap32(s.values) & ~15u);
  const Sent a = CopyKind(OwnMasks(pass, own, 0), fx, own, host(base, o.records), host(base, o.table), from, registers);
  const Sent b = CopyKind(PoolMasks(pass, own, pool, 0), at(base, pool_ea), pool, host(base, s.records), host(base, s.table), pool_from, registers);
  const uint64_t vertex = a.vertex | b.vertex, pixel = a.pixel | b.pixel;
  // Such a one may lie in the other shader's registers, where the order counts: from the start, then, in the game's order. (All that is
  // written so far AnyPass writes as well.)
  if (vertex == kAll || pixel == kAll) [[unlikely]] return AnyPass(ctx, base);
  uint8_t* const send = at(base, device + kToSend);
  const uint64_t v = raw64(send) | __builtin_bswap64(vertex), x = raw64(send + 8) | __builtin_bswap64(pixel);
  straw64(send, v), straw64(send + 8, x);
  // The device's first 10 KB: the two words and the registers of both shaders.
  mark(base, device + kToSend), mark(base, device + kToSend + 4096u);
  mark(base, device + kToSend + 8192u), mark(base, device + kPixel + 4095u);
  if (textures) return Textures(ctx, base, fx, pass, own, pool);
  return Done(base, ctx.r3.u32, pool_ea);
}

// The masks of one kind, kGroups groups a class, class after class: with one group a vector holds two classes, with two one.
template <uint32_t kGroups>
struct Masks {
  i4 changed, floats, textures, others;
  TT_INLINE Masks(const uint8_t* m, const uint8_t* c) {
    if constexpr (kGroups == 1) {
      changed = simde_mm_set1_epi64x(int64_t(raw64(c)));
      floats = bitsat(m), others = any(bitsat(m + 16), bitsat(m + 32)), textures = bitsat(m + 48);
    } else {
      changed = bitsat(c);
      floats = any(bitsat(m), bitsat(m + 16)), textures = bitsat(m + 112);
      others = any(any(bitsat(m + 32), bitsat(m + 48)), any(bitsat(m + 64), bitsat(m + 80)), bitsat(m + 96));
    }
  }
  TT_INLINE i4 Any() const { return both(any(floats, textures, others), changed); }
  TT_INLINE i4 Floats() const { return both(floats, changed); }
  TT_INLINE i4 Textures() const { return both(textures, changed); }  // (one group: the vertex shader's too)
  TT_INLINE i4 Others() const {
    if constexpr (kGroups == 1) return both(any(others, simde_mm_move_epi64(textures)), changed);
    else return both(others, changed);
  }
};

// Are the pass's sixteen mask pointers those of a pass in one block: the own masks from +88 on, the pool's behind them?
template <uint32_t kOwn, uint32_t kPool>
TT_INLINE bool OneBlock(const uint8_t* pass, uint32_t ea) {
  const i4 step = simde_mm_setr_epi32(0, 8, 16, 24);
  const i4 own_step = kOwn == 1 ? step : plus(step, step), pool_step = kPool == 1 ? step : plus(step, step);
  const i4 first = simde_mm_set1_epi32(int(ea + kMasks));
  const i4 own = plus(first, own_step), pool = plus(plus(first, simde_mm_set1_epi32(64 * kOwn)), pool_step);
  const i4 a = simde_mm_xor_si128(words(pass), own);
  const i4 b = simde_mm_xor_si128(words(pass + 16), plus(own, simde_mm_set1_epi32(32 * kOwn)));
  const i4 c = simde_mm_xor_si128(words(pass + 32), pool);
  const i4 d = simde_mm_xor_si128(words(pass + 48), plus(pool, simde_mm_set1_epi32(32 * kPool)));
  return !nonzero(any(any(a, b), any(c, d)));
}

template <uint32_t kOwn, uint32_t kPool>
TT_INLINE bool Commit(PPCContext& ctx, uint8_t* base, const uint8_t* fx) {
  const uint32_t ea = ld32(fx + 536), pool_ea = ld32(fx + 256);
  const uint8_t* const pass = at(base, ea);
  const Masks<kOwn> own(pass + kMasks, fx);
  const Masks<kPool> pool(pass + kMasks + 64 * kOwn, at(base, pool_ea));
  if (!OneBlock<kOwn, kPool>(pass, ea)) [[unlikely]] return AnyPass(ctx, base);
  if (ld32(fx + 696) && ld32(at(base, 0x825C1F90u))) [[unlikely]] return AnyPass(ctx, base);
  if (!nonzero(any(own.Any(), pool.Any()))) return Done(base, ctx.r3.u32, pool_ea);
  if (nonzero(any(own.Others(), pool.Others()))) [[unlikely]] return AnyPass(ctx, base);
  const bool textures = nonzero(any(own.Textures(), pool.Textures()));
  if (nonzero(any(own.Floats(), pool.Floats()))) return Floats(ctx, base, fx, pass, kOwn, kPool, textures);
  return Textures(ctx, base, fx, pass, kOwn, kPool);
}

}  // namespace effect_8244A540

inline bool n_8244A540(PPCContext& ctx, uint8_t* base) {
  using namespace effect_8244A540;
  const uint8_t* const fx = at(base, ctx.r3.u32);
  const uint64_t groups = ld64(fx + 288);  // own << 32 | pool
  if (groups == 0x0000000100000002ull) return Commit<1, 2>(ctx, base, fx);
  if (groups == 0x0000000100000001ull) return Commit<1, 1>(ctx, base, fx);
  if (groups == 0x0000000200000002ull) return Commit<2, 2>(ctx, base, fx);
  return AnyPass(ctx, base);
}

}  // namespace tt::native

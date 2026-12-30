// sub_820F0C20 - draws a bucket: everything collected for it, material by material, those of one effect together.
//
//   r3 = the bucket:  +0 -> its materials (+0 the material, +4 its first geometry's number), +4 how many, +6 whether +0 is there
//                     +8 -> its geometries (+0 the model, +4 which of its geometries, +6 the next one's number), +12, +14 the same
//     (number 0 of both is not used: a count of 1 is an empty bucket, a next of 0 the end)
//   a material:       +0 its class, +8 whether it waits to be drawn, +16 its effect's state (n_82159148.h), +20 -> the effect's file
//                     name, +44, +64 -> its techniques
//
//   for each material still waiting, in order: it and all later ones with the same file name (so that an effect's shaders are bound
//   once) are drawn: begin (the technique, for a skinned model or not), for each pass: begin pass, every geometry, end pass; end.
//   Then the bucket is empty again; memory it has not got yet is asked for (never in the calls recorded).
//
// The copy's time goes into the names. All start with the same 51 characters (the folder the shaders were built in)
// and it compares them byte by byte, fourteen instructions each, the material with itself included: 1,100 instructions for a bucket of
// one, 126,000 for one of 49 (of the 295,000 that drawing it executes). Here a material is not compared with itself, and of two
// names the last eight characters are looked at first, the shorter's end among them: equal names must have the same there, and
// different ones nearly never do. The few that agree there are compared whole, sixteen characters at a time.
//
// All materials are of one class and all models of another (in every call recorded). Its functions are written in here, each behind a
// test of the class's entry (draw_state.h): begin sub_820EFAD8 (with sub_8215B490), begin pass sub_820EF9F8, end pass sub_820EFA98, end
// sub_820EFBB8 (with sub_8215A1F0), a model's geometry sub_820F1A80 with sub_820EE938. Another entry is called as the game does.
// What they call in turn is called: the pass's states (sub_82159148), the constants (sub_8215A370), the draw (sub_820EE710).
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// without what both call (sub_82159148, sub_8215A370, sub_820EE710, sub_8244A540) a bucket of one material 1,008 cycles against 404
// (40 %), larger ones 7,287 against 1,901 (26 %) and 20,186 against 5,905 (29 %); a call with nothing to draw 22 against 17.
//
// It never declines and returns nothing.
#pragma once
#include "cpu/hot/natives/draw_state.h"

REX_EXTERN(sub_820C0038);

namespace tt::native {

namespace bucket_820F0C20 {

using draw::ld64, draw::mark_page, draw::method;

// ---- names ----------------------------------------------------------------------------------------------------------------------------

TT_INLINE uint64_t raw64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}
// Two names near the end of a page, or a short one: byte by byte, as the game does.
[[gnu::noinline, gnu::cold]] inline bool SameSlow(uint8_t* base, uint32_t a, uint32_t b) {
  for (;; ++a, ++b) {
    const uint8_t x = *at(base, a);
    if (x != *at(base, b)) return false;
    if (x == 0) return true;
  }
}
// A name with its length, found when it is first compared with another.
struct Name {
  uint32_t ea = 0;
  uint32_t end = 0;       // where its zero is, 0: not looked for yet; ~0: compare slowly
  const uint8_t* p = nullptr;
  uint64_t tail = 0;      // the eight bytes that end with it

  void Measure(uint8_t* base) {
    constexpr uint64_t k01 = 0x0101010101010101ull, k80 = 0x8080808080808080ull;
    p = at(base, ea);
    end = ~0u;
    const uint32_t room = 4096 - (ea & 4095);  // no page is touched that the name does not reach
    for (uint32_t k = 0; k + 8 <= room; k += 8) {
      const uint64_t v = raw64(p + k), zeros = (v - k01) & ~v & k80;  // the lowest bit set is right
      if (zeros == 0) continue;
      const uint32_t n = k + (uint32_t(__builtin_ctzll(zeros)) >> 3);
      if (n >= 16) end = n, tail = raw64(p + n - 7);
      return;
    }
  }
  TT_INLINE bool Is(uint8_t* base, uint32_t other) {
    if (other == ea) return true;
    if (end == 0) Measure(base);
    if ((other & 4095) + uint64_t(end) >= 4096) [[unlikely]] return SameSlow(base, ea, other);
    const uint8_t* const q = at(base, other);
    if (raw64(q + end - 7) != tail) [[likely]] return false;
    f4 differ = bxor(ldraw(p + end - 15), ldraw(q + end - 15));
    for (uint32_t k = 0; k + 16 <= end; k += 16) differ = bor(differ, bxor(ldraw(p + k), ldraw(q + k)));
    return !draw::any_bit(differ);
  }
};

// ---- a material ------------------------------------------------------------------------------------------------------------------------

// A material and its geometries. The bucket's tables are read again after every call, as the game does.
TT_INLINE void Draw(PPCContext& ctx, uint8_t* base, const uint8_t* bucket, uint32_t place, uint32_t material) {
  const uint8_t* const m = at(base, material);
  const auto first = [&] { return ld16(at(base, ld32(bucket) + place + 4)); };
  const uint32_t skinned = *at(base, ld32(at(base, ld32(bucket + 8) + 8 * first())) + 21) != 0;
  uint32_t f = method(base, material, 24), passes;
  if (f == 0x820EFAD8u) [[likely]] {
    passes = draw::Begin(ctx, base, material, skinned, true);
  } else {
    ctx.r3.u64 = material, ctx.r4.u64 = skinned, ctx.r5.u64 = 1, ctx.r6.u64 = 0;
    draw::CallGuest(ctx, base, f);
    passes = ctx.r3.u32;
  }
  for (int32_t pass = 0; pass < int32_t(passes); ++pass) {
    f = ld32(at(base, ld32(m) + 32));
    if (f == 0x820EF9F8u) [[likely]] {
      draw::BeginPass(ctx, base, material, uint32_t(pass));
    } else {
      ctx.r3.u64 = material, ctx.r4.u64 = uint32_t(pass);
      draw::CallGuest(ctx, base, f);
    }
    for (uint32_t link = first(); link != 0; link = ld16(at(base, ld32(bucket + 8) + 8 * link + 6))) {
      const uint8_t* const one = at(base, ld32(bucket + 8) + 8 * link);
      const uint32_t model = ld32(one), k = ld16(one + 4);
      f = method(base, model, 4);
      if (f == 0x820F1A80u) [[likely]] {
        draw::Geometry(ctx, base, model, k);
      } else {
        ctx.r3.u64 = model, ctx.r4.u64 = k;
        draw::CallGuest(ctx, base, f);
      }
    }
    f = ld32(at(base, ld32(m) + 36));
    if (f == 0x820EFA98u) [[likely]] {
      draw::EndPass(base);
    } else {
      ctx.r3.u64 = material;
      draw::CallGuest(ctx, base, f);
    }
  }
  f = ld32(at(base, ld32(m) + 28));
  if (f == 0x820EFBB8u) [[likely]] {
    draw::End(ctx, base);
  } else {
    ctx.r3.u64 = material;
    draw::CallGuest(ctx, base, f);
  }
}

// A table of the bucket that has no memory yet: 8 bytes from the thread's allocator.
[[gnu::noinline, gnu::cold]] inline void Allocate(PPCContext& ctx, uint8_t* base, uint32_t table) {
  st16(at(base, table + 6), 1), mark_page(base, table + 6);
  sub_820C0038(ctx, base);
  const uint32_t allocator = ld32(at(base, ld32(at(base, ctx.r13.u32)) + 4));
  ctx.r3.u64 = allocator, ctx.r4.u64 = 8, ctx.r5.u64 = 16;
  draw::CallGuest(ctx, base, method(base, allocator, 4));
  st32(at(base, table), ctx.r3.u32), mark_page(base, table);
}

}  // namespace bucket_820F0C20

inline bool n_820F0C20(PPCContext& ctx, uint8_t* base) {
  using namespace bucket_820F0C20;
  const uint32_t bucket = ctx.r3.u32, r1 = ctx.r1.u32;
  uint8_t* const b = at(base, bucket);
  ctx.r1.u64 = r1 - 192;

  const uint32_t n = ld16(b + 4);
  for (uint32_t i = 1; i < n; ++i) {
    const uint32_t material = ld32(at(base, ld32(b) + 8 * i));
    const uint8_t* const m = at(base, material);
    if (ld32(m + 8) == 0) continue;  // drawn with an earlier one
    Name name;
    for (uint32_t j = i; j < n; ++j) {
      // The same tables, the same names until something is drawn.
      const uint8_t* const materials = at(base, ld32(b));
      name = Name{ld32(m + 20)};
      uint32_t other;
      while (other = ld32(materials + 8 * j), !name.Is(base, ld32(at(base, other + 20))))
        if (++j == n) goto next;
      st32(at(base, other + 8), 0), mark_page(base, other + 8);
      Draw(ctx, base, b, 8 * j, other);
    }
  next:;
  }

  if (ld16(b + 6) == 0) [[unlikely]] Allocate(ctx, base, bucket);
  st16(b + 4, 1), mark_page(base, bucket + 4);
  if (ld16(b + 14) == 0) [[unlikely]] Allocate(ctx, base, bucket + 8);
  st16(b + 12, 1), mark_page(base, bucket + 12);
  ctx.r1.u64 = r1;
  return true;
}

}  // namespace tt::native

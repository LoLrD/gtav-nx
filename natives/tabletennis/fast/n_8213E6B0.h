// sub_8213E6B0 - copies a set of eight records of 64 bytes (light descriptions, by the look of them): r3 = to, r4 = from.
//
// A record is three vectors (bytes 0-47), two floats and four byte flags (48-59), and a last word (60-63) that the game does
// not copy: it stays as it is at the destination. The game goes field by field: 72 loads and 72 stores, an address for
// each vector, a card test at every step of the way, the floats through the scalar unit. Here a record is three vectors, one
// load of eight bytes and one of four, and the 512 bytes' cards are marked once. A signalling NaN's bits pass as they are,
// as in the copy (REX_NX_SNAN_PASS).
//
// Every captured call passes sets on 16-byte addresses that do not overlap (the original's vector loads drop an address's
// low bits, and overlapping sets would depend on its order): anything else runs the copy.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 154 cycles against 67 (43 %; 332 and 92 instructions).
#pragma once

namespace tt::native {

namespace lights_8213E6B0 {

constexpr int kLights = 8;
constexpr uint32_t kSize = 64, kBytes = kLights * kSize;

TT_INLINE void Copy(uint8_t* to, const uint8_t* from) {
  const f4 a = ldraw(from), b = ldraw(from + 16), c = ldraw(from + 32);
  uint64_t floats;
  uint32_t flags;
  std::memcpy(&floats, from + 48, 8);
  std::memcpy(&flags, from + 56, 4);
  straw(to, a), straw(to + 16, b), straw(to + 32, c);
  std::memcpy(to + 48, &floats, 8);
  std::memcpy(to + 56, &flags, 4);
}

// On the PC card() leaves out the pages the renderer never reads (the stack's, the image's); the generated code marks them.
TT_INLINE void Mark(uint8_t* base, uint32_t ea, uint32_t n) {
#if defined(__aarch64__)
  card(base, ea, n);
#else
  rex::memory::MarkStoreCardsAt(base, ea, n);
#endif
}

}  // namespace lights_8213E6B0

inline bool n_8213E6B0(PPCContext& ctx, uint8_t* base) {
  using namespace lights_8213E6B0;
  const uint32_t to = ctx.r3.u32, from = ctx.r4.u32;
  if (((to | from) & 15) != 0 || to - from + (kBytes - 1) < 2 * kBytes - 1) [[unlikely]] return false;
#if !defined(REX_NX_SNAN_PASS)
#error "this native copies float bits; without REX_NX_SNAN_PASS the copy quiets a signalling NaN"
#endif
  uint8_t* t = at(base, to);
  const uint8_t* f = at(base, from);
  asm("" : "+r"(t), "+r"(f));  // two addresses and constant offsets (GCC would add every light's up from the guest's)
#pragma GCC unroll 8
  for (int i = 0; i < kLights; ++i) Copy(t + i * kSize, f + i * kSize);
  Mark(base, to, kBytes);  // after the stores: who clears a card and reads must not find the old bytes
  return true;
}

}  // namespace tt::native

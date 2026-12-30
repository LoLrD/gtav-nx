// sub_823FF588 - the Flash player's variables: finds a variable of a scope by its name.
//
//   r3 -> the scope's list (+0 its first node), r4 -> the name; returns r3 = the variable (node + 4: value, type) or 0.
//   A node, 20 bytes: +0 name, +4 value, +8 type, +12 -> next, +16 the name's hash. Names are compared by hash alone; the first
//   node with it counts. The hash: letters as capitals, h = h * 16 + c, and what passes bit 28 is folded back onto bits 4-7.
//
// What the game asks for (46 calls recorded, four names): the third of 419 nodes, 36 times; node 318 of the same list, 6 times; node 21
// of 46, 3 times; a first node, once. So the time goes into two things, and each has a way around it:
//
//   - The hash of the same few names again and again. Most of them are strings of the executable's read-only section: their hash
//     is kept by address (g_known). One 64-bit word holds address and hash, so threads need no lock. Any other name is hashed eight
//     letters at once: up to seven of them the hash is a sum of shifted letters (Letters, three additions).
//   - The walk: a chain of loads, each waiting for the one before. But the nodes come from a pool that hands them out in order: 292
//     of 296 links in the recorded list lead to the node right behind. So where one link does, the next eight nodes are taken to
//     stand side by side, loaded all at once, and links and hashes are compared with what they must be: no load waits for
//     another. Nothing is assumed: each link the game would follow is checked, and at the first that leads elsewhere, or a hash
//     that fits, the walk goes on from that node. Memory is only read on the page of a node known to be there.
//
// Nothing is declined.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the mean of four calls 779 cycles against 213 (27 %), of another session 3,117 against 696 (22 %),
// with every line in the cache.
#pragma once

#include <atomic>

namespace tt::native {

namespace variables_823FF588 {

constexpr uint32_t kNext = 12, kNode = 20, kBlock = 8 * kNode;
constexpr uint32_t kPage = 4096;
constexpr uint32_t kReadOnly = 0x82000600u, kReadOnlyEnd = 0x8209B5D8u;  // the executable's .rdata

// ---- the hash ----------------------------------------------------------------------------------------------------------------
// The sum so far is kept as it is before the fold: the shift for the next letter drops its upper four bits anyway.
TT_INLINE uint32_t Fold(uint32_t t) { return (t & 0x0FFFFFFFu) ^ ((t >> 28) << 4); }
TT_INLINE uint32_t Next(uint32_t t, uint32_t c) { return ((t << 4) ^ ((t >> 28) << 8)) + c; }

constexpr uint64_t Bytes(uint8_t b) { return 0x0101010101010101ull * b; }

// Letters a-z of eight characters below 0x80 as capitals.
TT_INLINE uint64_t Capitals(uint64_t x) { return x - (((x + Bytes(0x80 - 'a')) & ~(x + Bytes(0x80 - 'z' - 1)) & Bytes(0x80)) >> 2); }

// At most seven characters, the last in the lowest byte: the sum of c << 4 * (characters behind it). Six cannot reach bit 28.
TT_INLINE uint32_t Letters(uint64_t x) {
  x = ((x >> 4) & 0x0FF00FF00FF00FF0ull) + (x & 0x00FF00FF00FF00FFull);
  x = ((x >> 8) & 0x00FFFF0000FFFF00ull) + (x & 0x0000FFFF0000FFFFull);
  return uint32_t(x) + (uint32_t(x >> 32) << 16);
}

// One character after another: what is left of a name at a page's end, and characters above 0x7F (they count as negative).
[[gnu::noinline, gnu::cold]] inline uint32_t HashSlow(const uint8_t* s, uint32_t t) {
  for (; *s; ++s) {
    int32_t c = int8_t(*s);
    if (c >= 'a' && c <= 'z') c -= 32;
    t = Next(t, uint32_t(c));
  }
  return Fold(t);
}

// The next characters of a name, at most eight, as capitals, the last in the lowest byte. n = 0: there are none; false: not in this way.
TT_INLINE bool Eight(const uint8_t* s, uint32_t name, uint64_t& x, uint32_t& n) {
  if ((name & (kPage - 1)) > kPage - 8) [[unlikely]] return false;
  uint64_t w;
  std::memcpy(&w, s, 8);
  const uint64_t zero = (w - Bytes(1)) & ~w & Bytes(0x80);  // its lowest bit: the name's end
  n = zero ? uint32_t(__builtin_ctzll(zero)) >> 3 : 8u;
  if (n == 0) return true;
  x = __builtin_bswap64(w) >> (64 - 8 * n);
  if (x & Bytes(0x80)) [[unlikely]] return false;
  x = Capitals(x);
  return true;
}

[[gnu::noinline]] inline uint32_t Hash(uint8_t* base, uint32_t name) {
  const uint8_t* s = at(base, name);
  uint64_t x;
  uint32_t n, t = 0;
  if (!Eight(s, name, x, n)) [[unlikely]] return HashSlow(s, t);
  if (n < 8) [[likely]] return n ? Fold(Letters(x)) : 0;
  t = Next(Letters(x >> 8), uint32_t(x) & 0xFFu);
  while (n == 8) {
    s += 8, name += 8;
    if (!Eight(s, name, x, n)) [[unlikely]] return HashSlow(s, t);
#pragma GCC unroll 1
    for (uint32_t left = 8 * n; left; left -= 8) t = Next(t, uint32_t(x >> (left - 8)) & 0xFFu);
  }
  return Fold(t);
}

// Read-only names: address << 32 | hash.
inline constinit std::atomic<uint64_t> g_known[64]{};

// ---- the walk ----------------------------------------------------------------------------------------------------------------
// Next and hash of a node and of the one behind it, as numbers: next, hash, next, hash.
TT_INLINE i4 Two(const uint8_t* p) {
#if defined(__aarch64__)
  uint64x2_t v;
  const uint64x1_t a = vld1_u64(reinterpret_cast<const uint64_t*>(p + kNext)), b = vld1_u64(reinterpret_cast<const uint64_t*>(p + kNode + kNext));
  __asm__("trn1 %0.2d, %1.2d, %2.2d" : "=w"(v) : "w"(a), "w"(b));
  return simde__m128i_from_neon_u8(vrev32q_u8(vreinterpretq_u8_u64(v)));
#else
  const i4 v = simde_mm_unpacklo_epi64(simde_mm_loadl_epi64(reinterpret_cast<const i4*>(p + kNext)),
                                       simde_mm_loadl_epi64(reinterpret_cast<const i4*>(p + kNode + kNext)));
  return simde_mm_castps_si128(swap(simde_mm_castsi128_ps(v)));
#endif
}
TT_INLINE i4 Same(i4 a, i4 b) { return simde_mm_cmpeq_epi32(a, b); }
TT_INLINE i4 Plus(i4 a, i4 b) { return simde_mm_add_epi32(a, b); }

// Of eight nodes (four comparisons with "the next is the node behind, the hash is the one wanted"): how many come before the first
// that ends the run, by its hash or its link. 8 or more: none does.
struct Ends {
  uint64_t first, second;  // of the pairs' first and second nodes; zero: none
#if defined(__aarch64__)
  TT_INLINE Ends(i4 a, i4 b, i4 c, i4 d) {
    const auto h = [](i4 v) { return vreinterpretq_u16_s64(simde__m128i_to_neon_i64(v)); };
    const uint8x16_t even = vreinterpretq_u8_u16(vtrn1q_u16(h(a), h(c))), odd = vreinterpretq_u8_u16(vtrn1q_u16(h(b), h(d)));
    const uint64x2_t v = vreinterpretq_u64_u8(vtrn1q_u8(even, odd));  // in each word: a byte a pair, in order
    const uint64x2_t e = veorq_u64(v, vdupq_n_u64(0xFFFFFFFFull));
    first = vgetq_lane_u64(e, 0), second = vgetq_lane_u64(e, 1);
  }
#else
  Ends(i4 a, i4 b, i4 c, i4 d) : first(0), second(0) {
    int pair = 0;
    for (i4 v : {a, b, c, d}) {
      const uint32_t m = uint32_t(simde_mm_movemask_ps(simde_mm_castsi128_ps(v))) ^ 5u;
      if (m & 3) first |= 0xFFull << (8 * pair);
      if (m & 12) second |= 0xFFull << (8 * pair);
      ++pair;
    }
  }
#endif
  TT_INLINE bool None() const { return (first | second) == 0; }
  TT_INLINE uint32_t Before() const {
    const auto pair = [](uint64_t e) { return uint32_t(__builtin_ctzll(e | e >> 32 | 1ull << 32)) >> 3; };
    const uint32_t a = 2 * pair(first), b = 2 * pair(second) + 1;
    return a < b ? a : b;
  }
};

// The node with this hash (or 0), from node n on. A node's address that is calculated instead of loaded is hidden from the compiler:
// it would see that the loaded number is the same and wait for that. (noipa: with its constant result known, no caller could end in
// a jump to it and each would need a stack frame.)
[[gnu::noinline, gnu::noipa]] inline bool Walk(PPCContext& ctx, uint8_t* base, uint32_t n, uint32_t want) {
  const uint32_t raw_want = __builtin_bswap32(want);
  const auto done = [&](uint32_t variable) {
    ctx.r3.u64 = variable;
    return true;
  };
  while (n) {
    const uint8_t* p = at(base, n);
    uint32_t link[2];  // next, hash
    std::memcpy(link, p + kNext, 8);
    if (link[1] == raw_want) return done(n + 4);
    const uint32_t next = __builtin_bswap32(link[0]);
    uint32_t behind = n + kNode;
    if (next != behind) {
      n = next;
      continue;
    }
    __asm__("" : "+r"(behind));
    n = behind;
    if ((n & (kPage - 1)) > kPage - kBlock) continue;
    // A run: eight nodes at a time, until one of them ends it or the page does.
    const i4 step = simde_mm_setr_epi32(2 * kNode, 0, 2 * kNode, 0), block = simde_mm_setr_epi32(kBlock, 0, kBlock, 0);
    i4 e0 = simde_mm_setr_epi32(int(n + kNode), int(want), int(n + 2 * kNode), int(want));
    i4 e1 = Plus(e0, step), e2 = Plus(e1, step), e3 = Plus(e2, step);
    p += kNode;
    do {
      prefetch(p + 320), prefetch(p + 384);
      const Ends ends(Same(Two(p), e0), Same(Two(p + 2 * kNode), e1), Same(Two(p + 4 * kNode), e2), Same(Two(p + 6 * kNode), e3));
      if (!ends.None()) {
        n += kNode * ends.Before();
        break;
      }
      e0 = Plus(e0, block), e1 = Plus(e1, block), e2 = Plus(e2, block), e3 = Plus(e3, block);
      n += kBlock, p += kBlock;
    } while ((n & (kPage - 1)) <= kPage - kBlock);
  }
  return done(0);
}

// A name that is not one of the known: its hash first (and noted, if it cannot change).
[[gnu::noinline]] inline bool Unknown(PPCContext& ctx, uint8_t* base, uint32_t n, uint32_t name, std::atomic<uint64_t>* note) {
  const uint32_t h = Hash(base, name);
  if (note) note->store(uint64_t(name) << 32 | h, std::memory_order_relaxed);
  return Walk(ctx, base, n, h);
}

}  // namespace variables_823FF588

inline bool n_823FF588(PPCContext& ctx, uint8_t* base) {
  using namespace variables_823FF588;
  const uint32_t name = ctx.r4.u32, first = ld32(at(base, ctx.r3.u32));
  if (name - kReadOnly >= kReadOnlyEnd - kReadOnly) return Unknown(ctx, base, first, name, nullptr);
  std::atomic<uint64_t>& known = g_known[(name ^ name >> 6) >> 2 & 63];
  const uint64_t k = known.load(std::memory_order_relaxed);
  if (uint32_t(k >> 32) != name) [[unlikely]] return Unknown(ctx, base, first, name, &known);
  return Walk(ctx, base, first, uint32_t(k));
}

}  // namespace tt::native

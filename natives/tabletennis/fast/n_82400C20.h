// sub_82400C20 - the Flash player lists the objects on the stage that can take the focus: r3 = the object to start at (the root).
// Returns nothing. sub_82400D38 runs it on a direction key, then picks the nearest listed object.
//
//   object: +4 its symbol (virtual)   +170 byte: children hidden   +173 byte: visible   +176 parent   +180 first child   +184 next sibling
//   0x82612BFC  the object with the focus     0x82614C2C  how many are listed (32 at most)     0x82615048  the list
//   0x82615044  the place in the list of the object with the focus
//
// In drawing order: an object that is visible, whose parent shows its children and whose symbol says so (virtual 24) goes on the
// list. The object with the focus, when it cannot be listed, is told so (its symbol's virtual 12, event 2) and loses it. The children
// follow in every case: a hidden object does not hide them here.
//
// What runs: about 1000 objects, six levels deep, 950 of them not visible, and not one that can take the focus. The original is a
// recursive function with a frame, two loads of globals and a chain of compares per object. This is one loop: child, else
// sibling, else up. It has the pending parents in a small array, the focus in a register, and asks for the objects ahead in the order
// of the walk before (each object is on its own cache lines, so the walk waits for memory more than for anything else).
// The two answers virtual 24 has in this game are written in: "never" (sub_8245A890: sprites, shapes, text) and a button's
// (sub_8240B650: yes, unless one of its actions is bound to a key). Any other, and the event, are real calls.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 999 objects 22,654 cycles against 8,926 (39 %), 1192 of a menu 27,379 against 10,848 (40 %), with every line in the cache. Without the
// two requests and the list it is 6,020 (27 %), and waits for every object.
#pragma once
#include <atomic>

namespace tt::native {

namespace focus_82400C20 {

constexpr uint32_t kFocus = 0x82612BFCu, kCount = 0x82614C2Cu, kFocusPlace = 0x82615044u, kList = 0x82615048u;
constexpr int kLevels = 64;

// The store card of a global: card() leaves out the program image, whose pages the renderer never watches; the bench asks for them.
TT_INLINE void Mark(uint8_t* base, uint32_t ea) { rex::memory::MarkStoreCardsAt(base, ea, 4); }

TT_INLINE uint32_t CallSymbol(PPCContext& ctx, uint8_t* base, uint32_t symbol, uint32_t target) {
  const uint32_t sp = ctx.r1.u32;
  ctx.r1.u32 = sp - 112;
  ctx.r3.u64 = symbol;
  REX_CALL_INDIRECT_FUNC(target);
  ctx.r1.u32 = sp;
  return ctx.r3.u32;
}

// Virtual 24 of a visible object's symbol.
TT_INLINE bool Selectable(PPCContext& ctx, uint8_t* base, uint32_t symbol) {
  const uint8_t* const s = at(base, symbol);
  const uint32_t target = ld32(at(base, ld32(s)) + 24);
  if (target == 0x8245A890u) return false;
  if (target == 0x8240B650u) {
    const uint32_t actions = s[10];
    if (actions == 0) return true;
    const uint8_t* const a = at(base, ld32(s + 16));
    uint32_t keys = 0;
    for (uint32_t i = 0; i < actions; ++i) keys |= ld16(a + 8 * i);
    return (keys & 0xFE00u) == 0;
  }
  return (CallSymbol(ctx, base, symbol, target) & 0xFFu) != 0;
}

// The two rare outcomes for an object. Returns the focus afterwards.
[[gnu::noinline, gnu::cold]] inline uint32_t Settle(PPCContext& ctx, uint8_t* base, uint32_t object, bool selectable) {
  uint8_t* const focus = at(base, kFocus);
  if (selectable) {
    uint8_t* const count = at(base, kCount);
    if (const uint32_t n = ld32(count); int32_t(n) < 32) {
      if (ld32(focus) == object) st32(at(base, kFocusPlace), n);
      st32(at(base, kList + 4 * n), object);
      st32(count, n + 1);
      Mark(base, kFocusPlace), Mark(base, kList + 4 * n), Mark(base, kCount);
      return ld32(focus);
    }
  }
  if (ld32(focus) == object) {
    const uint32_t symbol = ld32(at(base, object) + 4);
    ctx.r4.u64 = object, ctx.r5.u64 = 2, ctx.r6.u64 = 1;
    CallSymbol(ctx, base, symbol, ld32(at(base, ld32(at(base, symbol))) + 12));
    st32(focus, 0);
    Mark(base, kFocus);
  }
  return ld32(focus);
}

// The objects of the last walk, in its order. In a match 995 to 999 of 999 come at the same place again, so the lines of the eighth
// object ahead are asked for: without that each object is waited for in turn, and the walk took as long as the game's (96 % on the
// console, 2026-12-29). A hint only: every link is read and followed as before, and any thread may leave any address here.
constexpr uint32_t kRemembered = 2048, kAhead = 8;  // (the menus' largest walk has 1192)
alignas(64) inline std::atomic<uint32_t> g_order[kRemembered];

inline void List(PPCContext& ctx, uint8_t* base, uint32_t object) {
  uint32_t parents[kLevels];
  int level = 0;
  uint32_t focus = ld32(at(base, kFocus));
  for (uint32_t n = 0;; ++n) {
    const uint8_t* p = at(base, object);
    const uint8_t* const later = at(base, g_order[(n + kAhead) % kRemembered].load(std::memory_order_relaxed));
    prefetch(later + 170), prefetch(later + 187);  // the first and the last byte read; objects lie at any multiple of four
    g_order[n % kRemembered].store(object, std::memory_order_relaxed);
    bool selectable = false;
    if (p[173] != 0) {
      const uint32_t parent = ld32(p + 176);
      if (parent == 0 || at(base, parent)[170] == 0) {
        selectable = Selectable(ctx, base, ld32(p + 4));
        focus = ld32(at(base, kFocus));  // the call may have moved it
      }
    }
    if (selectable || object == focus) [[unlikely]] focus = Settle(ctx, base, object, selectable);

    if (const uint32_t child = ld32(p + 180); child != 0) {
      if (level < kLevels) [[likely]] {
        parents[level++] = object;
        object = child;
        continue;
      }
      for (uint32_t c = child; c != 0; c = ld32(at(base, c) + 184)) List(ctx, base, c);
      focus = ld32(at(base, kFocus));
    }
    // The next sibling, of this object or of the nearest one above that has one. The start's own siblings are not its business.
    uint32_t next;
    do {
      if (level == 0) return;
      next = ld32(p + 184);
      if (next != 0) break;
      p = at(base, parents[--level]);
    } while (true);
    object = next;
  }
}

}  // namespace focus_82400C20

inline bool n_82400C20(PPCContext& ctx, uint8_t* base) {
  focus_82400C20::List(ctx, base, ctx.r3.u32);
  return true;
}

}  // namespace tt::native

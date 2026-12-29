// sub_82400190 - the Flash player's script reads object[name]: r3 = a script object, r4 = the name (a value), r5 = where the value
// goes. Returns r3 = 1, or 0 with nothing written there when there is no such member. (Virtual 40 of a script object; the
// interpreter, sub_824039B8, calls it for every variable and member it reads, directly or from a sprite's own.)
//
// "this" is the object, "prototype" its prototype (made on the first question); any other name is looked up in the object's
// members, then among the built-in classes, then among the members of _global: tt_swf.h has the layouts.
//
// The original compares the name with both words byte by byte and hashes it byte by byte again for each of the three lists.
// Here it is loaded and hashed once, as a 64-bit word up to seven letters, and the lists are walked in one loop with the hash in
// memory order (nothing is byte-swapped but the links).
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// a member found soon 65 cycles against 26 (40 %), one far down a long list 9,762 and 19,436 against
// 3,532 and 7,054 (36 %), with every line in the cache.
#pragma once
#include "cpu/hot/natives/tt_swf.h"

namespace tt::native {

inline bool n_82400190(PPCContext& ctx, uint8_t* base) {
  using namespace swf;
  const uint32_t object = ctx.r3.u32, name_at = ctx.r4.u32, out = ctx.r5.u32;
  const uint64_t name = raw64(at(base, name_at));
  uint32_t text = BitsOf(name);
  if (const uint32_t type = TypeOf(name); type != kText) [[unlikely]] {
    // The original reads address 0 for a name that has no text; no script does that.
    if (type > kFloat || (type == kPooled && text == 0)) return false;
    text = Print(ctx, base, name_at, kTextBuffer, 1024, ctx.r1.u32 - 112);
  }
  if (text == 0) [[unlikely]] return false;
  uint64_t value;
  const bool found = Get(base, object, Read(base, text), value);
  if (found) [[likely]] {
    put64(at(base, out), value);
    card(base, out, 8);
  }
  ctx.r3.u64 = found;
  return true;
}

}  // namespace tt::native

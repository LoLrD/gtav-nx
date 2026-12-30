// sub_82148778 - the part of a box that the camera sees: a world box cut down to the view frustum, and a box around the rest.
//
//   f1 = near, f2 = far, f3 = the vertical field of view in degrees, f4 = width / height
//   r4 = the box, in and out:   +0 centre, +16 size (xyz)
//   r5 = the camera, rows X, Y, Z, T (a point p of the camera is p.x X + p.y Y + p.z Z + T in the world; it looks along -Z)
//   r10 = 0, or a sphere (xyz) : a plane that has the sphere's centre outside its offset is left out
//   returns 1; or 0 if nothing is left (centre, size and the vector at +32 become the game's zero vector) or the size is 0.
//
// In 57 of the 61 calls captured (two sessions) the box was in view as a whole, and all the cutting returned the corners it had
// started with. Most boxes are flat (a shadow on the table or the floor), with four corners and not eight. How it is done, and
// why it is exact: seen_box.h.
//
// The fourth words of centre and size are what the stack held (r1 - 692, r1 - 676).
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// a box in view 10,429 to 10,447 cycles against 227 to 276 (2 %); one that is cut 8,482 against 356.
#pragma once
#include "cpu/hot/natives/seen_box.h"

namespace tt::native {

namespace seen_box {

[[gnu::noinline, gnu::cold]] inline void Nothing(uint8_t* base, uint32_t box) {
  const f4 none = ldraw(at(base, 0x82616B20u));
  uint8_t* const out = at(base, box & ~15u);
  straw(out, none), straw(out + 16, none), straw(out + 32, none);
  card(base, box & ~15u, 48);
}

}  // namespace seen_box

inline bool n_82148778(PPCContext& ctx, uint8_t* base) {
  using namespace seen_box;
  const uint32_t box = ctx.r4.u32, stack = ctx.r1.u32, eye = ctx.r5.u32, sphere = ctx.r10.u32;  // (the library's sine uses r10 itself)
  uint8_t* const out = at(base, box & ~15u);
  uint64_t size_xy;
  uint32_t size_z;
  std::memcpy(&size_xy, out + 16, 8), std::memcpy(&size_z, out + 24, 4);
  if (((size_xy | size_z) & 0x0000807F0000807Full) == 0) {  // no exponent bit in x, y and z: a size of 0 (or too small to count)
    ctx.r3.u64 = 0;
    return true;
  }

  Scene s;
  Back back;
  Look(ctx, base, at(base, eye & ~15u), float(ctx.f1.f64), float(ctx.f2.f64), float(ctx.f3.f64), float(ctx.f4.f64), s, back);
  Bounds b;
  Left left{};
  if (sphere != 0) [[unlikely]] {
    Plane plane[6];
    Planes(s, 0.0f, plane);
    left.bits = LeftOut(plane, ld(at(base, sphere & ~15u)));
  }
  if (!See<false>(s, back, ld(out), ld(out + 16), left, b)) [[unlikely]] {
    Nothing(base, box);
    ctx.r3.u64 = 0;
    return true;
  }
  const uint8_t* const below = at(base, (stack - 704u) & ~15u);
  const f4 least = LastFrom(b.least, ld(below)), greatest = LastFrom(b.greatest, ld(below + 16));
  st(out + 16, sub(greatest, least));
  st(out, mul(add(least, greatest), splat(0.5f)));
  card(base, box & ~15u, 32);
  ctx.r3.u64 = 1;
  return true;
}

}  // namespace tt::native

// sub_820FB190 - a player's clothes: the skinned pose of the garment, and the leash that holds the simulated cloth to it.
//
//   r3 = the cloth:   +36 solver          +40 particle number of each garment vertex (u32)
//                     +48 give            +52 radius       +56 pull    (a vector a vertex, one number in all its words)
//                     +60 drawable, +64 +68 +72 which of its geometries    +104 count of pinned vertices (they come first)
//                     +108 the garment's bind-pose mesh    +124 skeleton pose    +220 leash on
//        a solver:    +28 positions now, +36 positions before: {particles, u16 count}; 16 bytes a particle: xyz and a fourth word
//        a mesh:      +0 vertex count, +16 D3D buffer, +28 vertices while locked, +62 has positions, +212 bytes a vertex, +219 locked
//
//   1. Palette, a 4x4 a bone (rows X, Y, Z, T): X, Y, Z as they are, T - (X rest.x + Y rest.y + Z rest.z).
//   2. sub_82155A10 skins the bind-pose mesh into the drawable's vertex buffer: vertex i of it is the pose S of i.
//   3. Pinned vertices: their particle is put on the pose, now and before (it moves with the body and has no speed).
//   4. The others are on a leash. With P the particle and D = P - S:
//          |D|2 < radius2: nothing happens (more than nine of ten vertices in the captures)
//          Q  = S + D / |D| * radius                     the nearest point of the sphere around the pose
//          P -= (P - Q) * min(1, pull / |P - Q| + give)
//
// The game does step 4 one vertex at a time, all of it for every vertex, and drops the result where the first line holds: two
// reciprocal roots in one chain, 242 cycles. Here four vertices take the first line's test together (squared distances as one
// vector), and only a vertex that fails it is put on a list, whose entries are solved eight at a time. So give and pull
// (40 KB) are read for the few alone.
//
// The order matters in one way: vertices on a seam share a particle, and the later one must see what the earlier one did. The
// list never holds a particle twice; a vertex whose particle may be in the list (a table by number modulo 1024 says so) has the
// list solved first and goes on the new one untested: solving a vertex inside its radius changes nothing.
// So a particle is read after every earlier vertex of its own, as in the game, and the results are the same bit for bit.
//
// A particle's fourth word is a NaN tag in some matches and a number in others: no sum here takes it, and step 4 leaves it as
// it is, as the game does. A radius with different words fails the quick test and is solved word by word as there. Declines
// on a vertex size that is no multiple of 16 (the game's are 96): the original's loads round each address down by itself.
//
// Cortex-A57 (llvm-mca over recorded calls), without sub_82155A10: 220,300 cycles against 18,398 (8 %), of another session 17,593.
#pragma once
#include <algorithm>
#include <type_traits>

#include "cpu/hot/natives/turn_a57.h"

namespace tt::native {

namespace garment_820FB190 {

using namespace turn_a57;

// ---- 1: the palette --------------------------------------------------------------------------------------------------------
TT_INLINE void Palette(const uint8_t* pose, const uint8_t* rest, uint32_t rest_step, uint32_t bones, uint8_t* out) {
  const f4 none = zero();
  for (; bones != 0; --bones, pose += 64, rest += rest_step, out += 64) {
    prefetch(rest + 8 * rest_step);
    const f4 x = ldraw(pose), y = ldraw(pose + 16), z = ldraw(pose + 32), t = ld(pose + 48), r = ld(rest);
    // (+0 to the last product: a sum of three -0 is +0 in the game.)
    const f4 moved = add(add(mulk<0>(swap(x), r), mulk<1>(swap(y), r)), add(mulk<2>(swap(z), r), none));
    straw(out, x), straw(out + 16, y), straw(out + 32, z);
    st(out + 48, sub(t, FirstToLast(moved)));  // the last word takes x: what the game's merges leave there
  }
}

// ---- locks (sub_82157A78, sub_82157B28) -------------------------------------------------------------------------------------
constexpr uint32_t kThroughD3D = 0x826167ECu;  // a byte: vertex buffers are locked by Direct3D; 0 here, their memory is used as it is

REX_EXTERN(sub_82155A10);
REX_EXTERN(sub_82157A78);
REX_EXTERN(sub_82157B28);

[[gnu::noinline, gnu::cold]] inline void Slow(PPCContext& ctx, uint8_t* base, uint32_t mesh, bool lock) {
  ctx.r3.u64 = mesh;
  if (lock) sub_82157A78(ctx, base); else sub_82157B28(ctx, base);
}
TT_INLINE void Lock(PPCContext& ctx, uint8_t* base, uint32_t mesh) {
  uint8_t* const m = at(base, mesh);
  const uint32_t buffer = ld32(m + 16);
  if (m[219] != 0 || buffer == 0) return;
  if (*at(base, kThroughD3D) != 0) return Slow(ctx, base, mesh, true);
  st32(m + 28, ld32(at(base, buffer) + 12) & ~3u);
  m[219] = 1;
  st32(m + 220, ld32(at(base, ld32(at(base, ctx.r13.u32) + 256)) + 332));  // the thread's id
  card(base, mesh + 28, 196);
}
TT_INLINE void Unlock(PPCContext& ctx, uint8_t* base, uint32_t mesh) {
  uint8_t* const m = at(base, mesh);
  if (m[219] == 0) return;
  if (*at(base, kThroughD3D) != 0) return Slow(ctx, base, mesh, false);
  m[219] = 0;
  card(base, mesh + 219, 1);
}

// ---- 4: the leash --------------------------------------------------------------------------------------------------------------
struct Garment {
  uint8_t* particles;
  const uint8_t *numbers, *pose, *radius, *give, *pull;
  uint32_t step;  // bytes from one vertex's pose to the next
};
struct Strays {
  uint8_t* particle[8];
  const uint8_t* pose[8];
  uint64_t row[8];  // the vertex's place in the tables of radius, give and pull
  uint32_t slot[8];  // its particle's place in `listed`
  uint32_t count;
  uint8_t listed[1024];  // by number modulo 1024: in the list
};
template <int I>
using Lane = std::integral_constant<int, I>;

// Moves the list's particles (all different), H * 4 at a time: H independent halves side by side, since each is one long chain.
template <int H>
TT_INLINE void Pull(const Garment& g, const Strays& s) {
  f4 p[H][4], q[H][4], length2[H], k[H];
  const f4 one = splat(1.0f), half = splat(0.5f), inf = splat(__builtin_inff()), none = zero();
  const f4 fourth = simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0, -1));
  for (int h = 0; h < H; ++h) {
    for (int i = 0; i < 4; ++i) p[h][i] = ld(s.particle[4 * h + i]), q[h][i] = sub(p[h][i], ld(s.pose[4 * h + i]));
    length2[h] = Squares(q[h][0], q[h][1], q[h][2], q[h][3]);
  }
  for (int h = 0; h < H; ++h) {
    // 1 / |D|: the estimate (0 for a distance of 0) and the game's own Newton step on top.
    const f4 raw = rsqrt(length2[h]), r = bandn(raw, eq(raw, inf));
    k[h] = madd(nmsub(length2[h], mul(r, r), one), mul(half, r), r);
  }
  const auto excess = [&](auto lane_, int h) __attribute__((always_inline)) {  // P - Q
    constexpr int I = decltype(lane_)::value;
    const int n = 4 * h + I;
    q[h][I] = sub(p[h][I], madd(mulk<I>(q[h][I], k[h]), ld(g.radius + s.row[n]), ld(s.pose[n])));
  };
  for (int h = 0; h < H; ++h) {
    excess(Lane<0>{}, h), excess(Lane<1>{}, h), excess(Lane<2>{}, h), excess(Lane<3>{}, h);
    k[h] = Squares(q[h][0], q[h][1], q[h][2], q[h][3]);
  }
  for (int h = 0; h < H; ++h) k[h] = rsqrt(k[h]);
  // Unused entries repeat the first: the same particle, the same result.
  const auto move = [&](auto lane_, int h) __attribute__((always_inline)) {
    constexpr int I = decltype(lane_)::value;
    const int n = 4 * h + I;
    const f4 radius = ld(g.radius + s.row[n]);
    const f4 keep = bor(gt(none, sub(lane<I>(length2[h]), mul(radius, radius))), fourth);
    const f4 share = maddk<I>(ld(g.pull + s.row[n]), k[h], ld(g.give + s.row[n]));
    st(s.particle[n], sel(keep, p[h][I], nmsub(q[h][I], sel(gt(one, share), share, one), p[h][I])));
  };
  move(Lane<0>{}, 0), move(Lane<1>{}, 0), move(Lane<2>{}, 0), move(Lane<3>{}, 0);
  if constexpr (H == 2) move(Lane<0>{}, 1), move(Lane<1>{}, 1), move(Lane<2>{}, 1), move(Lane<3>{}, 1);
}
[[gnu::noinline]] inline void Solve_820FB190(const Garment& g, Strays& s) {
  if (s.count == 0) return;
  for (uint32_t i = s.count; i < 8; ++i) s.particle[i] = s.particle[0], s.pose[i] = s.pose[0], s.row[i] = s.row[0];
  if (s.count > 4) Pull<2>(g, s); else Pull<1>(g, s);
  for (uint32_t i = 0; i < s.count; ++i) s.listed[s.slot[i]] = 0;
  s.count = 0;
}
// At most four vertices, of which one is outside its radius (16 bits a lane of `inside`) or has a particle that may be in the
// list. The test was made before anything here moves: a particle listed since is in doubt, solved in the meantime or not.
[[gnu::noinline]] inline void Collect_820FB190(const Garment& g, Strays& s, uint32_t first, uint32_t count, uint64_t inside) {
  uint32_t number[4], slot[4];
  bool take[4];
  for (uint32_t i = 0; i < count; ++i) {
    number[i] = ld32(g.numbers + 4ull * (first + i)), slot[i] = number[i] & 1023;
    take[i] = ((inside >> (16 * i)) & 1) == 0 || s.listed[slot[i]] != 0;
  }
  for (uint32_t i = 0; i < count; ++i) {
    if (!take[i]) continue;
    if (s.listed[slot[i]] != 0 || s.count == 8) Solve_820FB190(g, s);
    const uint32_t n = s.count++;
    const uint64_t row = 16ull * (first + i);
    s.particle[n] = g.particles + 16ull * number[i], s.pose[n] = g.pose + uint64_t(g.step) * (first + i);
    s.row[n] = row, s.slot[n] = slot[i], s.listed[slot[i]] = 1;
    for (uint32_t k = i + 1; k < count; ++k) take[k] |= slot[k] == slot[i];
    prefetch(g.give + row), prefetch(g.pull + row);
  }
}

// The quick test may be rough as long as it errs to the list's side: the squares come from fused steps, at most three units in
// the last place off, and the radius squared is taken 16 units short (an integer subtraction; 0 becomes a NaN, which fails).
template <uint32_t STEP>
TT_INLINE void Leash(const Garment& g, uint32_t vertex, uint32_t end) {
  Strays s;
  s.count = 0;
  std::memset(s.listed, 0, sizeof s.listed);
  const i4 slack = simde_mm_set1_epi32(16);
  const uint8_t* numbers = g.numbers + 4ull * vertex;
  const uint8_t* pose = g.pose + uint64_t(STEP) * vertex;
  const uint8_t* radius = g.radius + 16ull * vertex;
  for (; vertex + 4 <= end; vertex += 4, numbers += 16, pose += 4 * STEP, radius += 64) {
    prefetch(radius + 256);
    for (uint32_t i = 8; i < 12; ++i) prefetch(pose + i * STEP);
    uint64_t a, b;
    std::memcpy(&a, numbers, 8), std::memcpy(&b, numbers + 8, 8);
    a = __builtin_bswap64(a), b = __builtin_bswap64(b);  // two numbers each, the first one above
    const uint64_t n0 = a >> 32, n1 = uint32_t(a), n2 = b >> 32, n3 = uint32_t(b);
    const Columns d = Turn(sub(ld(g.particles + 16 * n0), ld(pose)), sub(ld(g.particles + 16 * n1), ld(pose + STEP)),
                           sub(ld(g.particles + 16 * n2), ld(pose + 2 * STEP)), sub(ld(g.particles + 16 * n3), ld(pose + 3 * STEP)));
    const f4 squares = madd(d.z, d.z, madd(d.y, d.y, mul(d.x, d.x)));
    const Words r = RawWords(radius);
    const f4 rx = swap(r.x);
    const f4 limit = simde_mm_castsi128_ps(simde_mm_sub_epi32(simde_mm_castps_si128(mul(rx, rx)), slack));
    const uint64_t inside = Lanes(band(gt(limit, squares), band(SameBits(r.x, r.y), SameBits(r.x, r.z))));
    const uint32_t listed = s.listed[n0 & 1023] | s.listed[a & 1023] | s.listed[n2 & 1023] | s.listed[b & 1023];
    if (~inside != 0 || listed != 0) [[unlikely]] Collect_820FB190(g, s, vertex, 4, inside);
  }
  if (vertex < end) Collect_820FB190(g, s, vertex, end - vertex, 0);
  Solve_820FB190(g, s);
}

// Any other step: every vertex goes on the list.
[[gnu::noinline, gnu::cold]] inline void LeashOther(const Garment& g, uint32_t vertex, uint32_t end) {
  Strays s;
  s.count = 0;
  std::memset(s.listed, 0, sizeof s.listed);
  for (; vertex < end; vertex += 4) Collect_820FB190(g, s, vertex, std::min(end - vertex, 4u), 0);
  Solve_820FB190(g, s);
}

}  // namespace garment_820FB190

inline bool n_820FB190(PPCContext& ctx, uint8_t* base) {
  using namespace garment_820FB190;
  const uint32_t cloth = ctx.r3.u32, stack = ctx.r1.u32;
  const uint8_t* const c = at(base, cloth);
  const auto pointer = [&](uint32_t ea) { return ld32(at(base, ea)); };

  // The geometry worn: drawable -> model -> geometry list -> 40 bytes an entry; one buffer of several, written in turn.
  const uint32_t drawable = ld32(c + 60);
  const uint32_t model = pointer(pointer(drawable + ((ld32(c + 64) + 16u) << 2)));
  const uint32_t entry = pointer(pointer(model + (ld32(c + 68) << 2)) + 4) + ld32(c + 72) * 40u;
  const uint32_t skin = pointer(entry);
  const uint32_t turn = *at(base, entry + 37) != 0 ? pointer(0x82616728u) : 0u;
  const uint32_t mesh = pointer(skin + (turn << 2));
  uint8_t* const m = at(base, mesh);
  const uint32_t step = ld32(m + 212);
  if ((step & 15) != 0) [[unlikely]] return false;

  // 1. The palette, on the stack as in the game.
  const uint32_t frame = stack - 240u, room = ld16(at(base, pointer(drawable + 8) + 12)) << 6;
  const uint32_t top = frame - room, palette = top + 80u;
  const uint8_t* const sp = at(base, ld32(c + 124));
  const uint8_t* const skeleton = at(base, ld32(sp + 4));
  const uint32_t matrices = pointer(ld32(sp + 24) + (ld16(sp + 34) << 3)), offsets = ld32(sp + 36);
  ctx.fpscr.enableFlushMode();
  const uint32_t rest = offsets != 0 ? pointer(offsets + 4) : ld32(skeleton) + 80u;
  Palette(at(base, matrices & ~15u), at(base, rest & ~15u), offsets != 0 ? 16u : 192u, ld16(skeleton + 12), at(base, palette));

  // 2. The pose.
  const uint32_t bind = ld32(c + 108);
  st32(at(base, frame), stack);
  st32(at(base, top), stack);
  ctx.r1.u32 = top;
  ctx.r3.u64 = bind, ctx.r4.u64 = palette, ctx.r5.u64 = room >> 6, ctx.r6.u64 = pointer(skin + 56);
  ctx.r7.u64 = 0, ctx.r8.u64 = ld32(m), ctx.r9.u64 = mesh, ctx.r10.u64 = turn;
  sub_82155A10(ctx, base);
  ctx.fpscr.enableFlushMode();

  const uint32_t pinned = uint32_t(std::max<int32_t>(int32_t(ld32(c + 104)), 0)), vertices = ld32(m);
  const bool leash = c[220] != 0 && int32_t(pinned) < int32_t(vertices);
  const uint32_t solver = ld32(c + 36);
  const uint32_t now = pointer(solver + 28), before = pointer(solver + 36);
  Garment g;
  g.particles = at(base, now & ~15u);
  g.numbers = at(base, ld32(c + 40));
  g.pose = at(base, frame + 80u), g.step = 0;  // a mesh without positions: the game reads one place of its frame
  if ((pinned != 0 || leash) && m[62] != 0) {
    Lock(ctx, base, mesh);
    g.pose = at(base, ld32(m + 28) & ~15u), g.step = step;
  }

  // 3. Pinned vertices.
  if (pinned != 0) {
    uint8_t* const last = at(base, before & ~15u);
    const uint8_t* pose = g.pose;
    for (uint32_t i = 0; i < pinned; ++i, pose += g.step) {
      const uint64_t particle = 16ull * ld32(g.numbers + 4ull * i);
      const f4 p = ldraw(pose);
      straw(last + particle, p), straw(g.particles + particle, p);
    }
    card(base, before, ld16(at(base, solver + 40)) * 16u);
  }
  // 4. The rest.
  if (leash) {
    g.radius = at(base, ld32(c + 52) & ~15u), g.give = at(base, ld32(c + 48) & ~15u), g.pull = at(base, ld32(c + 56) & ~15u);
    if (g.step == 96) [[likely]]
      Leash<96>(g, pinned, vertices);
    else
      LeashOther(g, pinned, vertices);
  }
  if (pinned != 0 || leash) card(base, now, ld16(at(base, solver + 32)) * 16u);

  Unlock(ctx, base, bind);
  Unlock(ctx, base, mesh);
  ctx.r1.u32 = stack;
  return true;
}

}  // namespace tt::native

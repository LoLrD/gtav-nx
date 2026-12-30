// What the steps of the cloths and of the net share: n_82341AA0.h, n_82342BF0.h and n_82343040.h.
//
// The cloth (r3 of all three):
//   +0 the wearer's root (its matrix, four rows, at +16; +4 -> +12 -> the skeleton), 0: a cloth without a wearer (the net)
//   +8 the first free particle (those before it are pinned)   +28 -> particles now, +36 -> a step ago (16 bytes: xyz, w)
//   +32 (halfword) and +52 the number of particles   +48, +160 the constraints   +168, +172 those that only stretch
//   +56, +58, +60 halfwords: sweeps, sweeps between two collision passes, sweeps between two of the stretch constraints
//   +64 the share of its speed a particle keeps in a step, +368 the length of the step it was meant for (the last step's)
//   +68 how much of the wearer's way the cloth is carried along, +72 how much less while the wearer gathers speed
//   +128 to +156 collision and constraint settings   +176 the root's matrix a step ago (+224 its position), +240 two steps ago
//   +256, +260 the bones the cloth collides with, +320 -> a matrix a bone   +352 how far the cloth is carried in this step
#pragma once

REX_EXTERN(sub_82341EF0);
REX_EXTERN(sub_823423A8);

namespace tt::native {

namespace cloth_steps {

#if defined(__aarch64__)
TT_INLINE void prefetch_write(uint8_t* p) { __builtin_prefetch(p, 1, 3); }
TT_INLINE f4 add_tagged(f4 a, f4 b) { return add(a, b); }
#else
TT_INLINE void prefetch_write(uint8_t*) {}
// a + b where both w may be NaN tags, one with a sign: a's comes out. Only so that the bench can compare them with the game's
// code, whose compiler took one order here and the other there. Nothing reads that sign.
TT_INLINE f4 add_tagged(f4 a, f4 b) {
  asm("addps %1, %0" : "+x"(a) : "x"(b));
  return a;
}
#endif

// ---- the particles ----------------------------------------------------------------------------------------------------------
// The free particles [from, from + count) of a cloth, now and a step ago. The two lie apart (Apart), and each particle is
// worked on by itself: carrying the cloth along and the step may be one pass over the memory, in any order.
struct Particles {
  uint8_t *now, *before;
  uint32_t now_ea, before_ea;
};
TT_INLINE Particles Find(uint8_t* base, const uint8_t* cloth) {
  const uint32_t now = ld32(cloth + 28) & ~15u, before = ld32(cloth + 36) & ~15u;
  return {at(base, now), at(base, before), now, before};
}
TT_INLINE bool Apart(const Particles& p, int32_t count) {
  const uint32_t size = uint32_t(count) * 16u, gap = p.now_ea - p.before_ea;
  return count <= 0 || (gap >= size && 0u - gap >= size);
}
TT_INLINE void Mark(uint8_t* base, const Particles& p, int32_t from, int32_t end) {
  const uint32_t size = uint32_t(end - from) * 16u;
  card(base, p.now_ea + uint32_t(from) * 16u, size), card(base, p.before_ea + uint32_t(from) * 16u, size);
}

struct Step {
  f4 carried;  // added to the particle, now and a step ago: its speed does not change by it
  f4 keep;     // of the way it went in the last step
  f4 fall;     // gravity's part of the way
};

// One particle: P += carried, P' += carried; then (Verlet) P' = P, P = P + ((P - P') * keep + fall). All four lanes alike.
template <bool kCarry, bool kStep>
TT_INLINE void Advance(uint8_t* now, uint8_t* before, const Step& s) {
  const f4 raw = ldraw(now);
  f4 p = swap(raw), q = ld(before);
  if constexpr (kCarry) p = add_tagged(s.carried, p), q = add_tagged(q, s.carried);
  if constexpr (!kStep) {
    st(now, p), st(before, q);
  } else {
    const f4 way = madd(sub(p, q), s.keep, s.fall);
    if constexpr (kCarry) st(before, p); else straw(before, raw);
    st(now, add(p, way));
  }
}
// Four at a time fill the core's window; the lines eight ahead are asked for (two streams, read and written).
template <bool kCarry, bool kStep>
inline void Run(const Particles& p, int32_t from, int32_t end, const Step& step) {
  if (from >= end) return;
  const Step s = step;
  uint8_t* now = p.now + int64_t(from) * 16;
  const int64_t to_before = p.before - p.now;
  uint32_t n = uint32_t(end - from);
  for (; n >= 4; n -= 4, now += 64) {
    uint8_t* const before = now + to_before;
    prefetch_write(now + 512), prefetch_write(before + 512);
    Advance<kCarry, kStep>(now, before, s), Advance<kCarry, kStep>(now + 16, before + 16, s);
    Advance<kCarry, kStep>(now + 32, before + 32, s), Advance<kCarry, kStep>(now + 48, before + 48, s);
  }
  for (; n != 0; --n, now += 16) Advance<kCarry, kStep>(now, now + to_before, s);
}

// ---- the wearer's way --------------------------------------------------------------------------------------------------------
// How far the wearer carries the cloth in this step, also left at +352:
//     W = root - root a step ago,  G = W - (root a step ago - root two steps ago)
//     carried = W * c68 + G * (G . W >= 0 ? -(c72 * c68) : 0)
inline f4 Carried(uint8_t* base, uint32_t cloth, const uint8_t* root) {
  uint8_t* const c = at(base, cloth);
  const f4 last = ld(c + 224);
  const f4 way = sub(ld(root + 64), last);
  const f4 gain = sub(way, sub(last, ld(c + 240)));
  const f4 m = mul(gain, way);
  const float share = ldf(c + 68), less = ldf(c + 72) * share;
  const bool faster = (get<0>(m) + get<1>(m)) + get<2>(m) >= 0.0f;
  const f4 carried = madd(gain, splat(faster ? -less : 0.0f), mul(way, splat(share)));
  st(c + 352, carried);
  card(base, cloth + 352, 16);
  return carried;
}

// The step's constants: f1 is its length t. keep = c64 * t / the last step's length, which is also left in the cloth for the
// time of the step (its old value comes back at the end), and fall = gravity * t * t. The game builds both vectors on its
// stack and sets three words of each: w is multiplied by what the stack holds there, `stack_w`.
TT_INLINE Step Begin(uint8_t* base, uint32_t cloth, double t, float stack_w) {
  uint8_t* const c = at(base, cloth);
  const float step = float(t), keep = float(double(ldf(c + 64) / ldf(c + 368)) * t);
  stf(c + 368, step), stf(c + 64, keep);
  card(base, cloth + 64, 4), card(base, cloth + 368, 4);
  const f4 gravity = ld(at(base, 0x825DBE50u));
  return {zero(), make(keep, keep, keep, stack_w), mul(mul(gravity, splat(step)), make(step, step, step, stack_w))};
}

// The end of a step: +64 has its old value again.
TT_INLINE void End(uint8_t* base, uint32_t cloth, float keep) {
  stf(at(base, cloth + 64), keep);
  card(base, cloth + 64, 4);
}

// A sweep over the constraints between now and a step ago (sub_823423A8), and one over the lengths alone (sub_82341EF0): natives
// of their own, called as the game does.
TT_INLINE void DampedSweep(PPCContext& ctx, uint8_t* base, uint32_t count, uint32_t now, uint32_t before, uint32_t records, uint32_t stiffness, float damping) {
  ctx.r3.u64 = count, ctx.r4.u64 = now, ctx.r5.u64 = before, ctx.r6.u64 = records, ctx.r7.u64 = 0, ctx.r9.u64 = stiffness;
  ctx.f1.f64 = double(damping);
  sub_823423A8(ctx, base);
}
TT_INLINE void Sweep(PPCContext& ctx, uint8_t* base, uint32_t count, uint32_t now, uint32_t records, float stiffness) {
  ctx.r3.u64 = count, ctx.r4.u64 = now, ctx.r5.u64 = records, ctx.f1.f64 = double(stiffness);
  sub_82341EF0(ctx, base);
}
constexpr uint32_t kOnes = 0x825DB920u, kZeros = 0x82616B30u;  // (1, 1, 1, 0) and zeros

}  // namespace cloth_steps

}  // namespace tt::native

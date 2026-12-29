// From mf2_nx (github.com/recomp-nx/mf2_nx at 03cb099df, GPL-3.0), app/src/cpu/mf2_native_collide.cpp. Reference code
// of the natives library, not built: see natives/README.md. Port 1163 (2026-12-26). Mafia II (title 545407E6),
// Mafia2_ReleaseDLL.xex of title update 4, XDK 2.0.9328, image at 88000000. PhysX 2.x: the box against a tree of
// bounding boxes, 88FD7908 (recursion, a callback at each leaf). The same loads, stores and calls in the same order; it
// checks the guest words at its address first. For another PhysX 2.x game: match by the code.

// mf2_nx (2026-12-17, gameplay CPU at the square of "Stary kraj"): sub_88FD7908 as native code (mf2_native_collide).
// The PhysX step's box-against-tree collider: from a node, the six bounding-box tests of a box against the node's
// box (the three axes, then three cross terms), into both children (the nearer first, by the box's direction), and at
// a leaf the collider's callback. It is the hottest game function between two Render frames (run wn1, the window
// profile: 6 % of the Render thread's samples there, 6-14 % of the workers'), where the main thread waits for the
// physics step before the next frame (the serialized part of a frame).
//
// What the recompiled function does, in the same order: the same loads and stores (the node counter at +96 with its
// card, the leaf's update of the box: the same words and cards), the same float operations (each single-precision
// result made as the recompiled code makes it: the double operation, then rounded to float; fused multiply-adds as
// std::fma in double), the same compares (ordered: false for a NaN), the same calls (the recursion with the return
// addresses of its two call sites; the callback through the function table with r3-r6 as the original sets them, the
// stack frame and LR it would see). Not reproduced: the saves of r25-r31 and f30 / f31 to the guest stack (dead after
// the return; the registers themselves are never changed here) and the volatile registers the one caller
// (sub_88FDA0xx, mf2_recomp.17) does not read (it returns right after the call). The node counter, LR save and back
// chain are written as the original writes them. mf2_native_collide off, or other guest code at the address: the
// recompiled function.
#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>

REXCVAR_DEFINE_BOOL(mf2_native_collide, true, "Game/Enhancements",
                    "The PhysX step's box-against-tree collider (sub_88FD7908) as native code (the same results)")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_88FD7908);

namespace {

inline uint32_t Ld32(const uint8_t *base, uint32_t ea) {
  uint32_t v;
  std::memcpy(&v, base + ea, 4);
  return __builtin_bswap32(v);
}
inline float LdF(const uint8_t *base, uint32_t ea) {
  const uint32_t u = Ld32(base, ea);
  float f;
  std::memcpy(&f, &u, 4);
  return f;
}
inline void St32(uint8_t *base, uint32_t ea, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + ea, &v, 4);
}
inline void StF(uint8_t *base, uint32_t ea, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  St32(base, ea, u);
}
inline void Card(uint8_t *base, uint32_t ea) { base[ea >> 12] = 0; }

// The recompiled code's single-precision operations (fadds, fsubs, fmuls, fmadds, fmsubs): in double, then rounded.
inline float Add(float a, float b) { return float(double(a) + double(b)); }
inline float Sub(float a, float b) { return float(double(a) - double(b)); }
inline float Mul(float a, float b) { return float(double(a) * double(b)); }
inline float MAdd(float a, float b, float c) { return float(std::fma(double(a), double(b), double(c))); }
inline float MSub(float a, float b, float c) { return float(std::fma(double(a), double(b), -double(c))); }
inline float Abs(float a) {  // the sign bit cleared (as the recompiled code clears it in the double)
  uint32_t u;
  std::memcpy(&u, &a, 4);
  u &= 0x7FFFFFFFu;
  std::memcpy(&a, &u, 4);
  return a;
}

// REX_CALL_INDIRECT_FUNC with Mafia2_ReleaseDLL's constants (generated/release/mf2_pch.h).
inline void Call(PPCContext &__restrict ctx, uint8_t *base, uint32_t target) {
  constexpr uint32_t kCodeBase = 0x88130000u;
  constexpr uint64_t kTable = 0x88000000ull + 0x1270000ull;
  PPCFunc *f = nullptr;
  if (target - kCodeBase < 0xF3CA88u + 0x10000u)
    f = *reinterpret_cast<PPCFunc **>(base + kTable + uint64_t(target - kCodeBase) * 2);
  if (!f) [[unlikely]] {
    ctx.last_indirect_target = target;
    f = rex::runtime::ResolveIndirectFunction(target);
  }
  f(ctx, base);
}

constexpr float kHalf = 0.5f;  // the image's 0x8800083C (REX_RO_CFG_F32 on the Switch: the constant)
constexpr float kZero = 0.0f;  // 0x88000844

// One call of sub_88FD7908: c the collider (r3), node (r4), the callback (r5) and its context (r6) as 64-bit register
// values, lr_in the return address the caller's bl left in LR.
void Collide(PPCContext &__restrict ctx, uint8_t *base, uint64_t c64, uint32_t node, uint64_t cb64, uint64_t cx64,
             uint32_t lr_in) {
  const uint32_t c = uint32_t(c64);
  // The prologue: __savegprlr_25's LR word at -8, the frame of 160 bytes with its back chain.
  const uint32_t sp_in = ctx.r1.u32;
  St32(base, sp_in - 8, lr_in);
  St32(base, sp_in - 160, sp_in);
  ctx.r1.u32 = sp_in - 160;
  ctx.fpscr.disableFlushMode();
  if (!(Ld32(base, c + 4) & 4)) {
    for (;;) {
      ctx.fpscr.disableFlushMode();
      const float n3 = LdF(base, node + 12);
      const uint32_t count = Ld32(base, c + 96);
      const float n0 = LdF(base, node + 0);
      const float sx = Add(n0, n3);
      const float n4 = LdF(base, node + 16), n1 = LdF(base, node + 4);
      const float wx = Sub(n3, n0);
      const float n5 = LdF(base, node + 20);
      const float sy = Add(n4, n1);
      const float n2 = LdF(base, node + 8);
      const float wy = Sub(n4, n1);
      const float sz = Add(n5, n2);
      const float g = LdF(base, c + 64);
      const float wz = Sub(n5, n2);
      const float a = LdF(base, c + 40);
      St32(base, c + 96, count + 1);
      Card(base, c + 96);
      const float cx = Mul(sx, kHalf), ex = Mul(wx, kHalf), cy = Mul(sy, kHalf), ey = Mul(wy, kHalf);
      const float cz = Mul(sz, kHalf), ez = Mul(wz, kHalf);
      const float dx = Sub(g, cx);
      if (Abs(dx) > Add(a, ex))
        break;
      const float h = LdF(base, c + 68);
      const float dy = Sub(h, cy);
      const float b = LdF(base, c + 44);
      if (Abs(dy) > Add(b, ey))
        break;
      const float i = LdF(base, c + 72);
      const float dz = Sub(i, cz);
      const float cc = LdF(base, c + 48);
      if (Abs(dz) > Add(cc, ez))
        break;
      const float f = LdF(base, c + 60);
      const float b_ez = Mul(b, ez), f_dy = Mul(f, dy);
      const float e = LdF(base, c + 56);
      if (Abs(MSub(e, dz, f_dy)) > MAdd(cc, ey, b_ez))
        break;
      const float a_ez = Mul(a, ez);
      const float d = LdF(base, c + 52);
      const float d_dz = Mul(d, dz);
      const float r2 = MAdd(cc, ex, a_ez);
      if (Abs(MSub(f, dx, d_dz)) > r2)
        break;
      const float e_dx = Mul(e, dx), a_ey = Mul(a, ey);
      const float p3 = MSub(d, dy, e_dx);
      if (Abs(p3) > MAdd(b, ex, a_ey))
        break;

      const uint32_t word = Ld32(base, node + 24);
      const uint32_t child = word & ~1u;
      if (!child) {
        // A leaf: the callback (r3 = +32, r4 = +36, r5 = the collider + 132, r6 its context), then its answer: bit 0
        // stops the walk (flag 4 at +4), bit 1 makes the collider's box the scaled one.
        const uint32_t r4 = Ld32(base, node + 36);
        const uint32_t r3 = Ld32(base, node + 32);
        ctx.r3.u64 = r3;
        ctx.r4.u64 = r4;
        ctx.r5.s64 = int64_t(c64) + 132;
        ctx.r6.u64 = cx64;
        ctx.ctr.u64 = cb64;
        ctx.lr = 0x88FD7BACu;
        Call(ctx, base, uint32_t(cb64));
        const uint32_t answer = ctx.r3.u32;
        if (answer & 1) {
          St32(base, c + 4, Ld32(base, c + 4) | 4);
          Card(base, c + 4);
        } else if (answer & 2) {
          ctx.fpscr.disableFlushMode();
          const float q0 = LdF(base, c + 28), q1 = LdF(base, c + 32);
          const float h0 = Mul(q0, kHalf);
          const float q2 = LdF(base, c + 36);
          const float h1 = Mul(q1, kHalf), h2 = Mul(q2, kHalf);
          const float s = LdF(base, c + 132);
          const float v0 = Mul(h0, s);
          StF(base, c + 52, v0);
          const float v1 = Mul(h1, s);
          StF(base, c + 56, v1);
          const float v2 = Mul(h2, s);
          StF(base, c + 60, v2);
          Card(base, c + 52);
          const float o1 = LdF(base, c + 20), o2 = LdF(base, c + 24), o0 = LdF(base, c + 16);
          StF(base, c + 64, Add(v0, o0));
          StF(base, c + 72, Add(v2, o2));
          StF(base, c + 68, Add(v1, o1));
          Card(base, c + 64);
          const float k56 = LdF(base, c + 56), k60 = LdF(base, c + 60), k52 = LdF(base, c + 52);
          StF(base, c + 40, Abs(k52));
          StF(base, c + 48, Abs(k60));
          StF(base, c + 44, Abs(k56));
          Card(base, c + 40);
        }
        break;
      }

      // Both children (40 bytes each): the one nearer the box's direction first; the node's child word is read again
      // after the call (the callback may change it).
      const uint32_t c0 = child, c1 = child + 40;
      const float q0 = LdF(base, c + 32), q1 = LdF(base, c + 36), q2 = LdF(base, c + 28);
      const float y0 = Add(LdF(base, c0 + 16), LdF(base, c0 + 4));
      const float z0 = Add(LdF(base, c0 + 20), LdF(base, c0 + 8));
      const float x0 = Add(LdF(base, c0 + 12), LdF(base, c0 + 0));
      const float y1 = Add(LdF(base, c1 + 16), LdF(base, c1 + 4));
      const float z1 = Add(LdF(base, c1 + 20), LdF(base, c1 + 8));
      const float x1 = Add(LdF(base, c1 + 12), LdF(base, c1 + 0));
      const float my0 = Mul(y0, kHalf), mz0 = Mul(z0, kHalf), mx0 = Mul(x0, kHalf);
      const float my1 = Mul(y1, kHalf), mz1 = Mul(z1, kHalf), mx1 = Mul(x1, kHalf);
      const float ddy = Sub(my0, my1), ddz = Sub(mz0, mz1), ddx = Sub(mx0, mx1);
      const float t = MAdd(q2, ddx, MAdd(q1, ddz, Mul(q0, ddy)));
      if (t > kZero) {
        Collide(ctx, base, c64, c1, cb64, cx64, 0x88FD7B44u);
        node = Ld32(base, node + 24) & ~1u;
      } else {
        Collide(ctx, base, c64, c0, cb64, cx64, 0x88FD7B58u);
        const uint32_t again = Ld32(base, node + 24) & ~1u;
        node = again ? again + 40 : 0;
      }
      if (Ld32(base, c + 4) & 4)
        break;
    }
  }
  // The epilogue: the frame popped; __restgprlr_25 leaves the saved LR in r12 and LR.
  ctx.r1.u32 = sp_in;
  ctx.r12.u64 = lr_in;
  ctx.lr = lr_in;
}

bool CodeIs(const uint8_t *base) {
  // mflr r12; bl __savegprlr_25 (any); stfd f30,-80(r1); stfd f31,-72(r1)
  static constexpr uint32_t kWords[4] = {0x7D8802A6u, 0, 0xDBC1FFB0u, 0xDBE1FFB8u};
  for (uint32_t k = 0; k < 4; ++k)
    if (kWords[k] && Ld32(base, 0x88FD7908u + 4 * k) != kWords[k]) {
      REXLOG_WARN("[native collide] sub_88FD7908: the guest code is not the expected one (word {} {:08X}): not used",
                  k, Ld32(base, 0x88FD7908u + 4 * k));
      return false;
    }
  return true;
}

}  // namespace

extern "C" REX_FUNC(sub_88FD7908) {
  static std::atomic<int8_t> use{-1};  // decided at the first call, read without a barrier (mf2_once.h's way)
  int8_t u = use.load(std::memory_order_relaxed);
  if (u < 0) [[unlikely]] {
    u = (REXCVAR_GET(mf2_native_collide) && CodeIs(base)) ? 1 : 0;
    use.store(u, std::memory_order_relaxed);
  }
  if (!u)
    return __imp__sub_88FD7908(ctx, base);
  Collide(ctx, base, ctx.r3.u64, ctx.r4.u32, ctx.r5.u64, ctx.r6.u64, uint32_t(ctx.lr));
}

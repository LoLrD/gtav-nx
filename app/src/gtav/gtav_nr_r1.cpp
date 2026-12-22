#include "gtav_check_scope.h"
#include "gtav_guest.h"
#include "gtav_race.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DEFINE_BOOL(gtav_nr_833cf8a0, false, "GTAV",
                    "Native step of the physics octree iterator: node lookup and handler dispatch");
REXCVAR_DEFINE_BOOL(gtav_nr_83165cd0, true, "GTAV",
                    "Native occlusion test of a projected eight-corner box against the depth tiles");
REXCVAR_DEFINE_INT32(gtav_nr_r1_check, 0, "GTAV", "Check every Nth native R1 dispatch or occlusion test (0 = off)");

REX_EXTERN(__imp__sub_833CF8A0);
REX_EXTERN(__imp__sub_83165CD0);
REX_EXTERN(__imp__sub_833A0858);
REX_EXTERN(__imp__sub_833CF570);
REX_EXTERN(sub_833CF728);
REX_EXTERN(sub_83165C00);
REX_EXTERN(sub_83161530);

#if defined(__aarch64__)
#define GTAV_R1_HOOK(NAME, HIGH, LOW) \
  REX_EXTERN(sub_##HIGH##LOW);        \
  static PPCFunc* const NAME = sub_##HIGH##LOW;
GTAV_R1_HOOK(kOcclusionHook, 8316, 5CD0)
#undef GTAV_R1_HOOK

namespace {
using namespace gtav::guest;
using gtav::MarkCards;

bool Flat(uint64_t at, uint32_t size) {
  const uint64_t end = at + size;
  return at != 0 && end <= 0x100000000ull && (!kHighOffset || at >= 0xE0000000u || end <= 0xE0000000u);
}

bool Overlaps(uint32_t a, uint32_t n, uint32_t b, uint32_t m) {
  return uint64_t(a) < uint64_t(b) + m && uint64_t(b) < uint64_t(a) + n;
}

template <uint32_t Address>
bool Sample() {
  const int32_t n = REXCVAR_GET(gtav_nr_r1_check);
  static thread_local uint32_t tick;
  return n > 0 && ++tick % uint32_t(n) == 0;
}

template <uint32_t Address>
void Report(bool ok, const char* part = "", size_t offset = 0) {
  static std::atomic<uint64_t> checks{}, errors{};
  const auto bad = ok ? errors.load(std::memory_order_relaxed) : errors.fetch_add(1, std::memory_order_relaxed) + 1;
  const auto n = checks.fetch_add(1, std::memory_order_relaxed) + 1;
  if (!ok && bad <= 32) REXLOG_WARN("[nr-r1] {:08X} MISMATCH on check {}, {} +{}", Address, n, part, offset);
  if ((n & (n - 1)) == 0) REXLOG_INFO("[nr-r1] {:08X} {} checked, {} mismatches", Address, n, bad);
}

bool Dispatch(PPCContext& ctx, uint8_t* base) {
  const uint64_t owner = ctx.r3.u64, out = ctx.r4.u64, sp = ctx.r1.u64;
  const uint32_t a = ctx.r3.u32, b = ctx.r4.u32, index = ctx.r5.u32, frame = ctx.r1.u32 - 112;
  if ((ctx.r1.u32 & 15) || ctx.r1.u32 < 112 || ((a | b) & 3) || index > 8191 || !Flat(frame, 112) || !Flat(a, 114) ||
      !Flat(b, 116) || Overlaps(frame, 112, a, 114) || Overlaps(frame, 112, b, 116) || Overlaps(a, 114, b + 114, 2))
    return false;

  const auto* src = Host(base, a);
  auto* dst = Host(base, b);
  uint32_t id;
  if (index == 8191) {
    id = Get16(src + 112);
  } else {
    const uint32_t slots = Get(src + 108);
    const uint64_t slot = uint64_t(slots) + index * 48u;
    if (!slots || (slot & 3) || !Flat(slot, 26) || Overlaps(frame, 112, slot, 26) || Overlaps(b + 114, 2, slot, 26))
      return false;
    id = Get16(Host(base, uint32_t(slot)) + 24);
  }
  const uint32_t table = Get(src + 80);
  const uint64_t addr = uint64_t(table) + (id << 5);
  if (!table || (table & 3) || !Flat(addr, 32) || Overlaps(frame, 112, addr, 32) || Overlaps(b + 114, 2, addr, 32))
    return false;
  const auto* node = Host(base, uint32_t(addr));
  const uint32_t next = Get16(node + 24);
  const bool tagged = dst[113] != 0;
  const uint64_t ahead = uint64_t(table) + (next << 5);
  if (next != 65535 && (!Flat(ahead, 32) || Overlaps(frame, 112, ahead, 32))) return false;

  auto* stack = Host(base, frame);
#if !defined(REX_LR_MOVES_ELIDE)
  Put(stack + 104, uint32_t(ctx.lr));
#endif
#if !defined(REX_NV_SAVES_ELIDE)
  vst1q_u8(stack + 88, vdupq_n_u8(0));
#endif
  Put(stack, uint32_t(sp));
  MarkCards(base, frame, 112);
  ctx.r1.u64 = sp - 112;
  Put16(dst + 114, id);
  MarkCards(base, b + 114, 2);
  if (next != 65535) __builtin_prefetch(Host(base, uint32_t(ahead)));

  if (tagged) {
    const uint32_t word = Get(node + 28), tag = word & 3;
    ctx.r3.u64 = out;
    ctx.r4.u64 = word & ~15u;
    ctx.r5.u64 = Get(node + 20);
    ctx.r6.u64 = Get(node + 16);
    ctx.r7.u64 = 1 + ((3 * tag) >> 1);
    ctx.r8.u64 = word;
    if (next != 65535) {
      ctx.r8.u64 = Get(Host(base, uint32_t(ahead)) + 28) & ~15u;
      __builtin_prefetch(Host(base, ctx.r8.u32));
    }
    ctx.r9.u64 = 3 * tag;
    ctx.r10.u64 = tag;
  } else {
    ctx.r5.u64 = id;
    ctx.r8.u64 = 0;
    ctx.r9.u64 = table;
    ctx.r10.u64 = next;
  }
  if (tagged)
    __imp__sub_833A0858(ctx, base);
  else
    __imp__sub_833CF570(ctx, base);
  if (ctx.r3.u8) {
    ctx.r3.u64 = Get16(dst + 114);
  } else {
    ctx.r3.u64 = owner;
    ctx.r4.u64 = out;
    sub_833CF728(ctx, base);
  }
  ctx.r1.u64 = sp;
#if !defined(REX_LR_MOVES_ELIDE)
  ctx.lr = Get(stack + 104);
#endif
  return true;
}

[[gnu::noinline]] void CheckDispatch(PPCContext& ctx, uint8_t* base) {
  constexpr uint32_t kStack = 1024;
  auto* stack = Host(base, ctx.r1.u32 - kStack);
  auto* id = Host(base, ctx.r4.u32 + 114);
  uint8_t before[kStack], after[kStack], id_before[2], id_after[2];
  std::memcpy(before, stack, kStack);
  std::memcpy(id_before, id, 2);
  PPCContext mine;
  std::memcpy(&mine, &ctx, sizeof(ctx));
  const auto mode = ctx.fpscr.getcsr();
  const bool ran = Dispatch(mine, base);
  if (ran) {
    std::memcpy(after, stack, kStack);
    std::memcpy(id_after, id, 2);
    std::memcpy(stack, before, kStack);
    std::memcpy(id, id_before, 2);
  }
  ctx.fpscr.setcsr(mode);
  __imp__sub_833CF8A0(ctx, base);
  if (!ran) return;
  const auto* actual = reinterpret_cast<const uint8_t*>(&mine);
  const auto* expected = reinterpret_cast<const uint8_t*>(&ctx);
  for (size_t i = 0; i < sizeof(ctx); ++i)
    if (actual[i] != expected[i]) return Report<0x833CF8A0>(false, "PPCContext", i);
  for (size_t i = 0; i < kStack; ++i)
    if (after[i] != stack[i]) return Report<0x833CF8A0>(false, "stack", i);
  Report<0x833CF8A0>(std::memcmp(id_after, id, 2) == 0, "node");
}

using V = float32x4_t;
using Mask = uint32x4_t;

V Read(const PPCVRegister& r) {
  return vld1q_f32(r.f32);
}
void Write(PPCVRegister& r, V x) {
  vst1q_f32(r.f32, x);
}

uint8x16_t Reverse(uint8x16_t x) {
  x = vrev64q_u8(x);
  return vextq_u8(x, x, 8);
}
V Load(const uint8_t* p) {
  return vreinterpretq_f32_u8(Reverse(vld1q_u8(p)));
}
void Store(uint8_t* p, V x) {
  vst1q_u8(p, Reverse(vreinterpretq_u8_f32(x)));
}
V Word(uint8_t* base, uint32_t addr) {
  return vreinterpretq_f32_u32(vdupq_n_u32(Get(Host(base, addr))));
}
template <int Lane>
V Splat(V x) {
  return vdupq_laneq_f32(x, Lane);
}

V Min(V a, V b) {
  return simde__m128_to_neon_f32(rex::ppc::vmx_min_ps(simde__m128_from_neon_f32(a), simde__m128_from_neon_f32(b)));
}
V Max(V a, V b) {
  return simde__m128_to_neon_f32(rex::ppc::vmx_max_ps(simde__m128_from_neon_f32(a), simde__m128_from_neon_f32(b)));
}

V Madd(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmaq_f32(c, a, b);
#else
  return vaddq_f32(vmulq_f32(a, b), c);
#endif
}
V Nms(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vnegq_f32(vfmaq_f32(vnegq_f32(c), a, b));
#else
  const Mask bits = vreinterpretq_u32_f32(vsubq_f32(vmulq_f32(a, b), c));
  return vreinterpretq_f32_u32(veorq_u32(bits, vdupq_n_u32(0x80000000u)));
#endif
}
V Estimate(V w) {
#if defined(REX_VMX_FAST_ESTIMATES)
  auto step = [w](V e) {
#if defined(REX_VRSQRTEFP_SELECT)
    return vmulq_f32(e, vrecpsq_f32(w, e));
#else
    return vmulxq_f32(e, vrecpsq_f32(w, e));
#endif
  };
  V e = step(vrecpeq_f32(w));
#if !defined(REX_VMX_ESTIMATE_ONE_STEP)
  e = step(e);
#endif
  return e;
#else
  return vdivq_f32(vdupq_n_f32(1), w);
#endif
}

constexpr uint32_t kVisible = 0x82003B40, kBounds = 0x83CC0550;
constexpr uint32_t kFrame = 544;

template <uint32_t Address, uint64_t Hi, uint64_t Lo>
V Constant([[maybe_unused]] uint8_t* base) {
#if defined(__SWITCH__) && !defined(REX_RO_CONSTANTS_OFF)
  return vreinterpretq_f32_u64(uint64x2_t{Lo, Hi});
#else
  return Load(Host(base, Address));
#endif
}

struct Projection {
  V point[8], lo, hi;
  V raw5, w, error, first, correction, inverse;
  Mask clipped;
};

bool Project(Projection& p, PPCContext& ctx, uint8_t* base) {
  const auto* matrix = Host(base, ctx.r3.u32);
  const auto* vertices = Host(base, ctx.r5.u32);
  const V mx = Load(matrix), my = Load(matrix + 16), mz = Load(matrix + 32), bias = Load(matrix + 48);
  const V one = vdupq_n_f32(1), scale = Read(ctx.v1), near_z = Word(base, 0x8200EF10);
  p.lo = Constant<kVisible, 0x7F7FFFFF7F7FFFFFull, 0x7F7FFFFF7F7FFFFFull>(base);
  p.hi = Constant<0x82003B50, 0xFF7FFFFFFF7FFFFFull, 0xFF7FFFFFFF7FFFFFull>(base);
  p.clipped = vdupq_n_u32(0);
  Mask magnitude = vdupq_n_u32(0);
  for (int i = 0; i < 8; i += 4) {
    V t[4];
    for (int j = 0; j < 4; ++j) {
      const V v = Load(vertices + 16 * (i + j));
      const V x = Madd(Splat<3>(v), mx, bias);
      t[j] = Madd(Splat<1>(v), mz, Madd(Splat<2>(v), my, x));
    }
    p.raw5 = t[1];
    p.w = vuzp1q_f32(vuzp1q_f32(t[0], t[1]), vuzp1q_f32(t[2], t[3]));
    const V e = Estimate(p.w);
    p.error = Nms(p.w, e, one);
    p.first = Madd(e, p.error, e);
    p.correction = Nms(p.w, p.first, one);
    p.inverse = Madd(p.first, p.correction, p.first);
    const V inv[] = {Splat<0>(p.inverse), Splat<1>(p.inverse), Splat<2>(p.inverse), Splat<3>(p.inverse)};
    for (int j = 0; j < 4; ++j) {
      const V z = Splat<1>(t[j]);
      p.clipped = vorrq_u32(p.clipped, vcgeq_f32(near_z, z));
      const V point = vcombine_f32(vget_high_f32(vmulq_f32(z, scale)), vget_high_f32(vmulq_f32(t[j], inv[j])));
      magnitude = vmaxq_u32(magnitude, vreinterpretq_u32_f32(vabsq_f32(point)));
      p.point[i + j] = point;
      p.lo = vminq_f32(point, p.lo);
      p.hi = vmaxq_f32(point, p.hi);
    }
  }
  return vmaxvq_u32(magnitude) < 0x7F800000u;
}

void PublishProjection(PPCContext& ctx, const Projection& p) {
  Write(ctx.v0, Splat<3>(p.inverse));
  Write(ctx.v1, p.lo);
  Write(ctx.v2, p.hi);
  Write(ctx.v5, p.raw5);
  Write(ctx.v6, Splat<2>(p.error));
  Write(ctx.v7, Splat<1>(p.first));
  Write(ctx.v8, Splat<2>(p.w));
  Write(ctx.v9, Splat<3>(p.error));
  Write(ctx.v10, Splat<3>(p.correction));
  Write(ctx.v11, vdupq_n_f32(1));
  Write(ctx.v12, Splat<3>(p.first));
  Write(ctx.v13, Splat<3>(p.w));
}

struct Edges {
  V y, dx, dy, product, cross;
};

Edges MakeEdges(V a, V b, V c, V d) {
  const V ca = vzip2q_f32(c, a), db = vzip2q_f32(d, b);
  const V y = vzip1q_f32(db, ca), x = vzip2q_f32(db, ca);
  const V dy = vsubq_f32(y, vextq_f32(y, y, 3)), dx = vsubq_f32(x, vextq_f32(x, x, 3));
  const V product = vmulq_f32(dy, x);
  return {y, dx, dy, product, Nms(dx, y, product)};
}

void Polygon(PPCContext& ctx, uint8_t* base, uint64_t sp, uint64_t tiles, V bounds) {
  auto* stack = Host(base, uint32_t(sp));
  const uint32_t a = ctx.r5.u32, b = ctx.r6.u32;
  const uint32_t fan[4][7] = {
      {a, b, 2, a, b, 2, a}, {a, b, 2, 3, a, b, 2}, {a, b, 2, 3, 4, a, b}, {a, b, 2, 3, 4, 5, a}};
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned j = 0; j < 7; ++j) Put(stack + 96 + 28 * i + 4 * j, fan[i][j]);
  const uint32_t row = uint32_t(sp) + 96 + (ctx.r7.u32 - 3) * 28;
  auto vertex = [&](uint32_t i) {
    const uint32_t id = Get(Host(base, row + 4 * i));
    return Load(Host(base, uint32_t(sp) + 224 + (id << 4)));
  };
  ctx.fpscr.enableFlushMode();
  const V shared = vertex(3);
  const Edges e = MakeEdges(vertex(0), vertex(1), vertex(2), shared);
  const Edges f = MakeEdges(shared, vertex(4), vertex(5), vertex(6));
  Store(stack + 320, e.dx);
  Store(stack + 336, e.dy);
  Store(stack + 352, e.cross);
  Store(stack + 368, f.dx);
  Store(stack + 384, f.dy);
  Store(stack + 400, f.cross);
  MarkCards(base, uint32_t(sp) + 96, 112);
  MarkCards(base, uint32_t(sp) + 320, 96);
  ctx.r3.u64 = tiles;
  ctx.r4.u64 = sp + 320;
  ctx.r5.u64 = sp + 368;
  ctx.r6.u64 = sp + 320;
  ctx.r7.u64 = sp + 224;
  ctx.r8.u64 = sp + 336;
  ctx.r9.u64 = sp + 352;
  ctx.r10.u64 = sp + 384;
  Write(ctx.v0, f.y);
  ctx.v1 = ctx.v10;
  Write(ctx.v2, bounds);
  Write(ctx.v9, e.cross);
  Write(ctx.v10, f.product);
  Write(ctx.v11, e.dx);
  Write(ctx.v12, f.cross);
  Write(ctx.v13, f.dx);
  sub_83161530(ctx, base);
}

V And(V v, Mask m) {
  return vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(v), m));
}

bool Scan(uint8_t* base, uint32_t start, uint32_t rows, uint32_t cols, V x, V y, V extent, V depth, V one,
          Mask abs_mask) {
  const V two = vdupq_n_f32(2), rx = Splat<3>(extent), ry = Splat<2>(extent);
  const V x1 = vaddq_f32(x, one);
  for (uint32_t j = 0; j < rows; ++j, y = vaddq_f32(y, two), start += 2048) {
    const Mask top = vcgeq_f32(ry, And(y, abs_mask));
    const Mask bottom = vcgeq_f32(ry, And(vaddq_f32(y, one), abs_mask));
    const V r0 = And(rx, top), r1 = And(rx, bottom);
    V left = x, right = x1;
    Mask hits = vdupq_n_u32(0);
    for (uint32_t i = 0; i < cols; ++i) {
      const auto* tile = Host(base, start + 32 * i);
      const V l = And(left, abs_mask), r = And(right, abs_mask);
      const Mask tl = vandq_u32(vcgtq_f32(depth, Load(tile)), vcgeq_f32(r0, l));
      const Mask tr = vandq_u32(vcgtq_f32(depth, Load(tile + 16)), vcgeq_f32(r0, r));
      const Mask bl = vandq_u32(vcgtq_f32(depth, Load(tile + 1024)), vcgeq_f32(r1, l));
      const Mask br = vandq_u32(vcgtq_f32(depth, Load(tile + 1040)), vcgeq_f32(r1, r));
      hits = vorrq_u32(hits, vorrq_u32(vandq_u32(top, vorrq_u32(tl, tr)), vorrq_u32(bl, br)));
      left = vaddq_f32(left, two);
      right = vaddq_f32(right, two);
    }
    if (vmaxvq_u32(hits)) return true;
  }
  return false;
}

void Rectangle(PPCContext& ctx, uint8_t* base, uint64_t sp, uint64_t tiles) {
  ctx.fpscr.enableFlushMode();
  const V lo = Read(ctx.v1), hi = Read(ctx.v2), distance = Read(ctx.v10), one = Read(ctx.v11);
  const V zero = vdupq_n_f32(0), half = vdupq_n_f32(0.5f), two = vdupq_n_f32(2);
  const V limit = vcombine_f32(vget_low_f32(Word(base, 0x820450A8)), vget_low_f32(Word(base, 0x82001A6C)));
  const V xy = vzip1q_f32(limit, vextq_f32(limit, limit, 2));
  const V bias = Word(base, 0x8202B360);
  const V scale = Constant<0x820A8E90, 0x3F0000003F000000ull, 0x3F8000003F000000ull>(base);
  const V expand = Constant<0x820A8EA0, 0x4000000040000000ull, 0x3F80000040000000ull>(base);
  const V bx = Constant<0x820A8EB0, 0x000000003F000000ull, 0x000000003F000000ull>(base);
  const V by = Constant<0x820A8EC0, 0, 0x3F0000003F000000ull>(base);
  const Mask abs_mask = vreinterpretq_u32_f32(Constant<0x820A8E40, 0x7FFFFFFF7FFFFFFFull, 0x7FFFFFFF7FFFFFFFull>(base));

  const V e = Estimate(distance), error = Nms(distance, e, one);
  Write(ctx.v8, error);
  const V depth = Madd(e, error, e);
  const V upper = Madd(Min(Max(hi, zero), xy), two, bias);
  Write(ctx.v0, depth);
  Write(ctx.v9, bias);
  Write(ctx.v12, upper);
  Write(ctx.v13, two);

  const V low = vmulq_f32(vrndq_f32(vmulq_f32(lo, scale)), expand);
  const V box = Min(Max(vzip2q_f32(vrndpq_f32(hi), low), zero), limit);
  const auto ints = simde__m128i_to_neon_u32(rex::ppc::simde_mm_vctsxs(simde__m128_from_neon_f32(box)));
  Store(Host(base, uint32_t(sp) + 80), vreinterpretq_f32_u32(ints));
  MarkCards(base, uint32_t(sp) + 80, 16);
  const uint32_t x0 = vgetq_lane_u32(ints, 3), x1 = vgetq_lane_u32(ints, 2);
  const uint32_t y0 = vgetq_lane_u32(ints, 1), y1 = vgetq_lane_u32(ints, 0);
  ctx.r3.s64 = ctx.r4.s64 = int32_t(0x820B0000u);
  ctx.r8.s64 = int32_t(0x820A8E40u);
  ctx.r9.u64 = y0 << 6;
  ctx.r5.u64 = ctx.r9.u64 + x0;
  ctx.r6.u64 = y1;
  ctx.r7.u64 = uint64_t(x1) - x0;
  ctx.r10.u64 = tiles + (ctx.r5.u32 << 4);
  bool hit = false;
  if (int32_t(y1 - y0) > 0) {
    const uint32_t rows = (y1 - y0 + 1) >> 1;
    const uint32_t start = ctx.r10.u32;
    ctx.r8.u64 = ctx.r10.u64 + 1024 + uint64_t(rows) * 2048;
    ctx.r5.u64 = 0;
    ctx.r6.s64 = -1008;
    if (ctx.r7.s32 > 0) {
      const uint32_t cols = (ctx.r7.u32 + 1) >> 1;
      ctx.r9.u64 = cols;
      ctx.r10.s64 = -1024;
      const V lower = vsubq_f32(vmulq_f32(Min(Max(lo, zero), xy), two), bias);
      const V l = vmulq_f32(vrndq_f32(lower), half), h = vmulq_f32(vrndpq_f32(upper), half);
      const V center = vmulq_f32(vaddq_f32(l, h), half), extent = vmulq_f32(vsubq_f32(h, l), half);
      const V x = vsubq_f32(vaddq_f32(Splat<3>(box), bx), Splat<3>(center));
      const V y = vsubq_f32(vaddq_f32(Splat<1>(box), by), Splat<2>(center));
      hit = Scan(base, start, rows, cols, x, y, extent, depth, one, abs_mask);
    }
  }
  Write(ctx.v1, hit ? Load(Host(base, kVisible)) : zero);
}

bool Runnable(const PPCContext& ctx, uint8_t* base) {
  const uint32_t n = ctx.r7.u32, sp = ctx.r1.u32 - kFrame;
  if (n < 3 || n > 6 || ctx.r1.u32 < kFrame || ((sp | ctx.r3.u32 | ctx.r4.u32 | ctx.r5.u32) & 15) ||
      !Flat(sp, kFrame) || !Flat(ctx.r3.u32, 64) || !Flat(ctx.r5.u32, 128) || !Flat(ctx.r6.u32, n) ||
      Overlaps(sp, kFrame, ctx.r3.u32, 64) || Overlaps(sp, kFrame, ctx.r5.u32, 128) ||
      Overlaps(sp, kFrame, ctx.r6.u32, n))
    return false;
  if ((Get(Host(base, kBounds + 32)) & 3) != 3 || Get(Host(base, 0x82001A6C)) > 0x42800000 ||
      Get(Host(base, 0x820450A8)) > 0x42800000 || !Flat(ctx.r4.u32, 66 * 1024))
    return false;
  const auto* indices = Host(base, ctx.r6.u32);
  for (uint32_t i = 0; i < n; ++i)
    if (indices[i] >= 8) return false;
  return true;
}

bool Occlusion(PPCContext& ctx, uint8_t* base) {
  const uint64_t old_sp = ctx.r1.u64, sp = old_sp - kFrame, tiles = ctx.r4.u64;
  const uint32_t n = ctx.r7.u32;
  const auto* indices = Host(base, ctx.r6.u32);
  ctx.fpscr.enableFlushMode();
  Projection p;
  if (!Project(p, ctx, base)) return false;

  const V floor = Load(Host(base, kBounds)), ceiling = Load(Host(base, kBounds + 16));
  const V hi = Min(Max(p.hi, floor), ceiling), lo = Min(Max(p.lo, floor), ceiling);
  const V view = Read(ctx.v3), z = Splat<1>(p.lo);
  const Mask outside = vorrq_u32(vcgtq_f32(hi, vextq_f32(view, view, 2)), vcgtq_f32(view, lo));
  const bool reject = vgetq_lane_u64(vreinterpretq_u64_u32(outside), 1) || vminvq_u32(vcgtq_f32(Read(ctx.v4), z));
  const bool clipped = vmaxvq_u32(p.clipped) != 0;
  V distance = vdupq_n_f32(0);
  if (!reject && !clipped) {
    distance = Max(vsubq_f32(z, Read(ctx.v2)), distance);
    if (!vminvq_u32(vcgtq_f32(distance, vdupq_n_f32(0))) || vmaxvq_u32(vreinterpretq_u32_f32(distance)) >= 0x7F800000u)
      return false;
  }

  auto* stack = Host(base, uint32_t(sp));
  Put(stack, uint32_t(old_sp));
  ctx.r1.u64 = sp;
  PublishProjection(ctx, p);
  for (int i = 0; i < 8; ++i) Store(stack + 96 + 16 * i, p.point[i]);
  for (uint32_t i = 0; i < n; ++i) std::memcpy(stack + 224 + 16 * i, stack + 96 + 16 * indices[i], 16);
  MarkCards(base, uint32_t(sp), 4);
  MarkCards(base, uint32_t(sp) + 96, 128 + 16 * n);
  ctx.r3.u64 = sp + 176;
  ctx.r4.u64 = uint32_t(indices[n - 1]) << 4;
  ctx.r5.u64 = 0;
  ctx.r6.u64 = 1;
  ctx.r8.u64 = 2;
  ctx.r9.s64 = int32_t(kBounds);
  ctx.r10.s64 = int32_t(0x83CC0000u);

  if (reject) {
    ctx.v1 = ctx.v11;
  } else if (clipped) {
    ctx.r10.s64 = int32_t(0x820A9258u);
    Write(ctx.v1, Word(base, ctx.r10.u32));
  } else {
    const V bounds = vzip2q_f32(p.hi, p.lo);
    ctx.r3.u64 = sp + 224;
    ctx.r4.u64 = ctx.r7.u64;
    Write(ctx.v3, vdupq_n_f32(3));
    Write(ctx.v10, distance);
    sub_83165C00(ctx, base);
    if (ctx.r3.u8)
      Rectangle(ctx, base, sp, tiles);
    else
      Polygon(ctx, base, sp, tiles, bounds);
  }
  ctx.r1.u64 = old_sp;
  return true;
}

struct OcclusionRun {
  PPCContext ctx;
  std::array<uint8_t, kFrame> frame;
  bool ran = false;
};

struct OcclusionInput {
  PPCContext ctx;
  std::array<uint8_t, kFrame> frame;
  uint32_t mode;
};

template <class Run>
void RunOcclusion(OcclusionRun& r, const OcclusionInput& input, uint8_t* base, Run run) {
  std::memcpy(&r.ctx, &input.ctx, sizeof(PPCContext));
  auto* frame = Host(base, r.ctx.r1.u32 - kFrame);
  std::memcpy(frame, input.frame.data(), kFrame);
  r.ctx.fpscr.setcsr(input.mode);
  if constexpr (std::is_same_v<decltype(run(r.ctx, base)), bool>)
    r.ran = run(r.ctx, base);
  else
    run(r.ctx, base);
  std::memcpy(r.frame.data(), frame, kFrame);
}

bool SameAnswer(const OcclusionRun& a, const OcclusionRun& b) {
  return std::memcmp(a.ctx.v1.u8, b.ctx.v1.u8, 16) == 0 && a.ctx.r1.u64 == b.ctx.r1.u64;
}

bool SameRun(const OcclusionRun& a, const OcclusionRun& b) {
  return std::memcmp(&a.ctx, &b.ctx, sizeof(PPCContext)) == 0 && a.frame == b.frame;
}

std::string RegisterDifferences(const OcclusionRun& mine, const OcclusionRun& theirs) {
  const auto* a = reinterpret_cast<const uint8_t*>(&mine.ctx);
  const auto* b = reinterpret_cast<const uint8_t*>(&theirs.ctx);
  std::string at;
  for (size_t i = 0; i < sizeof(PPCContext); i += 8)
    if (std::memcmp(a + i, b + i, 8) != 0) at += fmt::format(" +{}", i);
  for (size_t i = 0; i < kFrame; i += 16)
    if (std::memcmp(mine.frame.data() + i, theirs.frame.data() + i, 16) != 0) at += fmt::format(" stack+{}", i);
  return at;
}

void OriginalOcclusion(PPCContext& ctx, uint8_t* base) {
  __imp__sub_83165CD0(ctx, base);
}

void CompareWhole(const OcclusionRun& mine, const OcclusionRun& theirs) {
  const auto* actual = reinterpret_cast<const uint8_t*>(&mine.ctx);
  const auto* expected = reinterpret_cast<const uint8_t*>(&theirs.ctx);
  const auto &after = mine.frame, &frame = theirs.frame;
  for (size_t i = 0; i < sizeof(PPCContext); ++i)
    if (actual[i] != expected[i]) return Report<0x83165CD0>(false, "PPCContext", i);
  for (size_t i = 0; i < kFrame; ++i)
    if (after[i] != frame[i]) return Report<0x83165CD0>(false, "frame", i);
  Report<0x83165CD0>(true);
}

void CompareAnswers(const OcclusionInput& input, uint8_t* base, const OcclusionRun& mine, const OcclusionRun& theirs) {
  static std::atomic<uint64_t> checks{}, answers{}, registers{}, changed{}, tiles{}, visible{};
  const auto n = checks.fetch_add(1, std::memory_order_relaxed) + 1;
  visible += vmaxvq_u32(vreinterpretq_u32_f32(Read(theirs.ctx.v1))) != 0;
  tiles += mine.ctx.r3.u64 != input.ctx.r1.u64 - kFrame + 176;
  if (!SameRun(mine, theirs)) {
    OcclusionRun mine_again, theirs_again;
    RunOcclusion(mine_again, input, base, Occlusion);
    RunOcclusion(theirs_again, input, base, OriginalOcclusion);
    const bool answer = !SameAnswer(mine, theirs);
    const bool repeats = SameAnswer(mine, mine_again) && SameAnswer(theirs, theirs_again);
    const auto bad = (answer ? repeats ? answers : changed : registers).fetch_add(1, std::memory_order_relaxed) + 1;
    if (bad <= 16)
      REXLOG_WARN("[nr-r1] box occlusion check {}: {}, the original repeats its registers {}, differences at{}", n,
                  !answer ? "the same answer, other registers" : repeats ? "ANOTHER ANSWER" : "inputs changed",
                  SameRun(theirs, theirs_again), RegisterDifferences(mine, theirs));
  }
  if ((n & (n - 1)) == 0 || n % 65536 == 0)
    REXLOG_INFO("[nr-r1] box occlusion: {} checked ({} read the depth tiles, {} answered visible): {} other answers, {} "
                "with inputs changed between the runs, {} with the same answer and other registers", n, tiles.load(),
                visible.load(), answers.load(), changed.load(), registers.load());
}

[[gnu::noinline]] void CheckOcclusion(PPCContext& ctx, uint8_t* base) {
  const gtav::CheckScope scope;
  OcclusionInput input;
  std::memcpy(&input.ctx, &ctx, sizeof(PPCContext));
  auto* frame = Host(base, ctx.r1.u32 - kFrame);
  std::memcpy(input.frame.data(), frame, kFrame);
  input.mode = ctx.fpscr.getcsr();
  OcclusionRun mine, theirs;
  RunOcclusion(mine, input, base, Occlusion);
  RunOcclusion(theirs, input, base, OriginalOcclusion);
  if (mine.ran) {
    CompareWhole(mine, theirs);
    CompareAnswers(input, base, mine, theirs);
  }
  std::memcpy(frame, theirs.frame.data(), kFrame);
  std::memcpy(&ctx, &theirs.ctx, sizeof(PPCContext));
}
}  // namespace
#endif

namespace gtav {
bool TryNative833CF8A0(PPCContext& ctx, uint8_t* base) {
#if defined(__aarch64__)
  if (REXCVAR_GET(gtav_nr_833cf8a0) && REXCVAR_GET(gtav_native_rewrites)) {
    if (Sample<0x833CF8A0>()) {
      CheckDispatch(ctx, base);
      return true;
    }
    if (Dispatch(ctx, base)) return true;
  }
#endif
  return false;
}

bool TryNative83165CD0(PPCContext& ctx, uint8_t* base) {
#if defined(__aarch64__)
  if (REXCVAR_GET(gtav_nr_race) && REXCVAR_GET(gtav_nr_83165cd0) && REXCVAR_GET(gtav_native_rewrites)) [[unlikely]] {
    static Race race{"occlusion", "the copy", Race::kThread};
    return race.Run(ctx, base, kOcclusionHook, [](PPCContext& c, uint8_t* b) { return Runnable(c, b) && Occlusion(c, b); });
  }
  if (REXCVAR_GET(gtav_nr_83165cd0) && REXCVAR_GET(gtav_native_rewrites) && Runnable(ctx, base)) [[likely]] {
    if (Sample<0x83165CD0>()) {
      CheckOcclusion(ctx, base);
      return true;
    }
    if (Occlusion(ctx, base)) return true;
  }
#endif
  return false;
}
}  // namespace gtav

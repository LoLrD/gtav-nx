#include "gtav_guest.h"
#include "gtav_race.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DEFINE_BOOL(gtav_nr_expr, true, "GTAV", "Native evaluation of the animation expressions whose operations it covers");
REXCVAR_DEFINE_INT32(gtav_nr_expr_check, 0, "GTAV", "Check every Nth native animation expression against the original (0 = off)");
REXCVAR_DEFINE_BOOL(gtav_diag_expr_ops, false, "GTAV",
                    "Diagnostics: count the operations in the animation expressions the game evaluates, logged every 10 s "
                    "as [expr-ops]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(sub_834260A0);
REX_EXTERN(__imp__sub_834260A0);
REX_EXTERN(__imp__sub_824FEFF0);
REX_EXTERN(__imp__sub_824FF578);
REX_EXTERN(__imp__sub_825176D8);
REX_EXTERN(__imp__sub_822174F8);
REX_EXTERN(__imp__sub_834206A8);
REX_EXTERN(__imp__sub_8341D708);
REX_EXTERN(__imp__sub_8341D9D8);
REX_EXTERN(sub_8341DAA0);
REX_EXTERN(sub_83420D18);

namespace {
using namespace gtav::guest;

void Original(PPCContext& ctx, uint8_t* base);

constexpr uint32_t kHeader = 16;
constexpr uint32_t kOps = 74;

std::array<std::atomic<uint64_t>, kOps + 1> g_ops{};
std::atomic<uint64_t> g_calls{0};
std::atomic<int64_t> g_logged_at{0};

void LogOps() {
  const int64_t now =
      std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
  int64_t last = g_logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_logged_at.compare_exchange_strong(last, now) || !last) return;
  std::string line;
  for (uint32_t op = 0; op <= kOps; ++op)
    if (const uint64_t n = g_ops[op].exchange(0, std::memory_order_relaxed)) line += fmt::format(" {}:{}", op, n);
  REXLOG_INFO("[expr-ops] 10 s, {} expressions, operation:count{}", g_calls.exchange(0, std::memory_order_relaxed), line);
}

void CountOps(uint8_t* base, uint32_t expr) {
  const uint32_t count = Get16(Host(base, expr + 12));
  const uint8_t* ops = Host(base, expr + kHeader + Get(Host(base, expr + 4)) + Get(Host(base, expr + 8)));
  for (uint32_t i = 0; i < count; ++i)
    g_ops[ops[i] < kOps ? ops[i] : kOps].fetch_add(1, std::memory_order_relaxed);
  g_calls.fetch_add(1, std::memory_order_relaxed);
  LogOps();
}

#if defined(__aarch64__)
using V = float32x4_t;

constexpr uint32_t kFrame = 4960;
constexpr uint32_t kWorldSlot = 400;
constexpr uint32_t kBlendSlot = 448;
constexpr uint32_t kStackDepth = 280;
constexpr uint32_t kWrites = 512;
constexpr uint32_t kValuesMost = 65536;
constexpr uint32_t kLine = 64;
constexpr uint32_t kDataAhead = 256;
constexpr uint32_t kArgsAhead = 128;

constexpr uint32_t Rdata(uint32_t high, uint32_t low) { return (high << 16) + low; }

V FromBits(uint32x4_t v) { return vreinterpretq_f32_u32(v); }
uint32x4_t Bits(V v) { return vreinterpretq_u32_f32(v); }
V Zero() { return vdupq_n_f32(0.0f); }

V LoadV(uint8_t* base, uint32_t at) {
  const uint8x16_t v = vrev64q_u8(vld1q_u8(Host(base, at & ~15u)));
  return vreinterpretq_f32_u8(vextq_u8(v, v, 8));
}

V SplatWord(uint32_t bits) { return FromBits(vdupq_n_u32(bits)); }

V SplatOf(V v, uint32_t word) {
  uint32_t lanes[4];
  vst1q_u32(lanes, Bits(v));
  return SplatWord(lanes[3 - (word & 3)]);
}

V Identity() {
  constexpr float lanes[4] = {1.0f, 0.0f, 0.0f, 0.0f};
  return vld1q_f32(lanes);
}

V MulAdd(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmaq_f32(c, a, b);
#else
  return vaddq_f32(vmulq_f32(a, b), c);
#endif
}

V Mask(uint32_t lanes, V yes, V no) {
  const uint32_t m[4] = {lanes & 1 ? ~0u : 0u, lanes & 2 ? ~0u : 0u, lanes & 4 ? ~0u : 0u, lanes & 8 ? ~0u : 0u};
  return vbslq_f32(vld1q_u32(m), yes, no);
}

V Conjugate(V q) { return Mask(1, q, vsubq_f32(Zero(), q)); }

V WithoutW(V v) { return Mask(1, Zero(), v); }

V SwapEnds(V v) { return vcopyq_laneq_f32(vcopyq_laneq_f32(v, 1, v, 3), 3, v, 1); }

V Dot(V a, V b) {
  const V products = vmulq_f32(a, b);
  const V pairs = vpaddq_f32(products, products);
  return vpaddq_f32(pairs, pairs);
}

V NegMulSub(V a, V b, V c) {
#if defined(REX_VMX_FUSED_MADD)
  return vnegq_f32(vfmaq_f32(vnegq_f32(c), a, b));
#else
  return FromBits(veorq_u32(Bits(vsubq_f32(vmulq_f32(a, b), c)), vdupq_n_u32(0x80000000u)));
#endif
}

V Reciprocal(V v) {
#if defined(REX_VMX_FAST_ESTIMATES)
  const auto step = [v](V e) {
#if defined(REX_VRSQRTEFP_SELECT)
    return vmulq_f32(e, vrecpsq_f32(v, e));
#else
    return vmulxq_f32(e, vrecpsq_f32(v, e));
#endif
  };
#if defined(REX_VMX_ESTIMATE_ONE_STEP)
  return step(vrecpeq_f32(v));
#else
  return step(step(vrecpeq_f32(v)));
#endif
#else
  return vdivq_f32(vdupq_n_f32(1.0f), v);
#endif
}

V ReciprocalRoot(V v) {
#if !defined(REX_VMX_FAST_ESTIMATES)
  return vdivq_f32(vdupq_n_f32(1.0f), vsqrtq_f32(v));
#elif !defined(REX_VMX_ESTIMATE_ONE_STEP) && !defined(REX_VRSQRTEFP_SELECT)
  const auto step = [v](V e) { return vmulxq_f32(e, vrsqrtsq_f32(vmulxq_f32(v, e), e)); };
  return step(step(vrsqrteq_f32(v)));
#else
  const auto step = [v](V e) { return vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e)); };
  const V first = vrsqrteq_f32(v);
#if defined(REX_VMX_ESTIMATE_ONE_STEP)
  const V e = step(first);
#else
  const V e = step(step(first));
#endif
  const uint32x4_t special =
      vorrq_u32(vceqq_f32(first, Zero()), vceqq_f32(vabsq_f32(first), vdupq_n_f32(__builtin_inff())));
  return vbslq_f32(special, first, e);
#endif
}

V Normalized(V v) {
  const V half = vdupq_n_f32(0.5f), square = Dot(v, v), e = ReciprocalRoot(square);
  return vmulq_f32(v, MulAdd(e, NegMulSub(half, vmulq_f32(square, vmulq_f32(e, e)), half), e));
}

V Rotate(V a, V q) {
  const V n = vsubq_f32(Zero(), a);
  const V swapped = vrev64q_f32(q);
  const V d0 = vmulq_f32(Mask(1, a, n), q);
  const V d1 = vmulq_f32(Mask(13, a, n), vextq_f32(q, q, 2));
  const V d2 = vmulq_f32(Mask(7, a, n), swapped);
  const V d3 = vmulq_f32(Mask(11, a, n), vextq_f32(swapped, swapped, 2));
  return vpaddq_f32(vpaddq_f32(d0, d2), vpaddq_f32(d1, d3));
}

V MinV(V a, V b) {
  return simde__m128_to_neon_f32(rex::ppc::vmx_min_ps(simde__m128_from_neon_f32(a), simde__m128_from_neon_f32(b)));
}

V MaxV(V a, V b) {
  return simde__m128_to_neon_f32(rex::ppc::vmx_max_ps(simde__m128_from_neon_f32(a), simde__m128_from_neon_f32(b)));
}

struct Write {
  uint32_t at;
  std::array<uint8_t, 16> before;
};

struct Journal {
  uint32_t count = 0;
  bool full = false;
  std::array<Write, kWrites> writes;
};

struct Pose {
  uint8_t* base;
  uint32_t values, offsets, bones, transforms, variables, variable_count;
  Journal* journal;

  uint32_t ValueAt(uint32_t index) const { return values + Get16(Host(base, offsets + 2 * index)); }

  uint32_t BoneAt(uint32_t index) const {
    const uint32_t bone = Get16(Host(base, bones + 2 * index));
    return bone == 0xFFFFu ? 0 : transforms + bone * 64;
  }

  void Note(uint32_t at) const {
    if (journal->count == kWrites) {
      journal->full = true;
      return;
    }
    Write& w = journal->writes[journal->count++];
    w.at = at;
    std::memcpy(w.before.data(), Host(base, at), 16);
  }

  void Store(uint32_t at, V v) const {
    at &= ~15u;
    if (journal) [[unlikely]] Note(at);
    const uint8x16_t bytes = vrev64q_u8(vreinterpretq_u8_f32(v));
    vst1q_u8(Host(base, at), vextq_u8(bytes, bytes, 8));
    Mark(base, at, 16);
  }

  void StoreWord(uint32_t at, uint32_t bits) const {
    at &= ~3u;
    if (journal) [[unlikely]] Note(at & ~15u);
    Put(Host(base, at), bits);
    Mark(base, at, 4);
  }
};

Pose PoseOf(uint8_t* base, uint32_t at, Journal* journal) {
  return {base,
          Get(Host(base, at)),
          Get(Host(base, at + 4)),
          Get(Host(base, at + 8)),
          Get(Host(base, at + 16)),
          Get(Host(base, at + 24)),
          Get(Host(base, at + 48)),
          journal};
}

bool Covered(uint8_t* base, uint32_t expr) {
  constexpr uint64_t kLeft = 0x1FFull << 18 | 3ull << 36 | 1ull << 41 | 1ull << 52;
  static constexpr auto kLeftOut = [] {
    std::array<uint8_t, 64> out{};
    for (uint32_t op = 0; op < 64; ++op) out[op] = kLeft >> op & 1 ? 0xFF : 0;
    return out;
  }();
  const uint32_t count = Get16(Host(base, expr + 12));
  const uint8_t* ops = Host(base, expr + kHeader + Get(Host(base, expr + 4)) + Get(Host(base, expr + 8)));
  const uint8x16x4_t left_out = vld1q_u8_x4(kLeftOut.data());
  uint8x16_t bad = vdupq_n_u8(0);
  uint32_t i = 0;
  for (; i + 16 <= count; i += 16) {
    const uint8x16_t op = vld1q_u8(ops + i);
    bad = vorrq_u8(bad, vorrq_u8(vqtbl4q_u8(left_out, op), vcgeq_u8(op, vdupq_n_u8(kOps))));
  }
  bool good = vmaxvq_u8(bad) == 0;
  for (; i < count; ++i) good &= ops[i] < kOps && (ops[i] >= 64 || kLeftOut[ops[i]] == 0);
  return good && count != 0;
}

V BoneWord(const Pose& pose, uint32_t bone, uint32_t word) {
  return SplatWord(Get(Host(pose.base, bone + 4 * word)));
}

V PushValue(const Pose& pose, const uint8_t* arg) {
  const uint32_t index = Get16(arg), at = pose.ValueAt(index);
  if (arg[7] == 0 && Get(Host(pose.base, at)) != 0xFFFFFFFFu) return LoadV(pose.base, at);
  const uint32_t kind = arg[4];
  if (kind > 2) return kind == 37 || kind == 38 ? LoadV(pose.base, Rdata(0x8201, 0x3940)) : Identity();
  const uint32_t bone = pose.BoneAt(index);
  if (!bone) return Identity();
  return LoadV(pose.base, bone + (kind == 0 ? 16 : kind == 1 ? 0 : 32));
}

V Call(PPCContext& ctx, uint8_t* base, uint32_t guest, V a, V b, V c) {
  vst1q_f32(ctx.v1.f32, a);
  vst1q_f32(ctx.v2.f32, b);
  vst1q_f32(ctx.v3.f32, c);
  CallGuest(ctx, base, guest);
  return vld1q_f32(ctx.v1.f32);
}

V ToAngles(PPCContext& ctx, uint8_t* base, V q) {
  return SwapEnds(Call(ctx, base, Rdata(0x824F, 0xF578), SwapEnds(q), SplatWord(0x80000000u), Zero()));
}

V FromAngles(PPCContext& ctx, uint8_t* base, V v) {
  return Call(ctx, base, Rdata(0x8251, 0x76D8), v, LoadV(base, Rdata(0x8200, 0x1570)), LoadV(base, Rdata(0x8202, 0x0850)));
}

struct World {
  V turn, place;
};

World WorldOf(PPCContext& ctx, uint8_t* base, uint32_t args, uint32_t pose, uint32_t parent) {
  const uint32_t out = ctx.r1.u32 + kWorldSlot;
  ctx.r3.u64 = args;
  ctx.r4.u64 = pose;
  ctx.r5.u64 = out;
  ctx.r6.u64 = parent;
  CallGuest(ctx, base, Rdata(0x8341, 0xD708));
  return {LoadV(base, out), LoadV(base, out + 16)};
}

V ToLocal(uint32_t kind, V v, const World& world) {
  const V back = Conjugate(world.turn);
  if (kind == 1) return Rotate(v, back);
  return Rotate(Conjugate(back), Rotate(WithoutW(vsubq_f32(v, world.place)), back));
}

V PushComponent(PPCContext& ctx, const Pose& pose, const uint8_t* arg) {
  const uint32_t index = Get16(arg), at = pose.ValueAt(index), kind = arg[4], word = arg[6];
  if (arg[7] == 0) {
    const uint32_t bits = Get(Host(pose.base, at + 4 * word));
    if (bits != 0xFFFFFFFFu)
      return arg[5] == 1 ? SplatOf(ToAngles(ctx, pose.base, LoadV(pose.base, at)), word) : SplatWord(bits);
  }
  const uint32_t bone = kind <= 2 ? pose.BoneAt(index) : 0;
  if (!bone) return Zero();
  if (kind == 1) return SplatOf(ToAngles(ctx, pose.base, LoadV(pose.base, bone)), word);
  return BoneWord(pose, bone, word + (kind == 0 ? 4 : 8));
}

V IsSet(const Pose& pose, const uint8_t* arg) {
  const uint32_t bits = Get(Host(pose.base, pose.ValueAt(Get16(arg)) + 4 * arg[6]));
  return SplatWord(bits == 0xFFFFFFFFu ? 0 : 0xFFFFFFFFu);
}

bool Relative(const Pose& pose, const uint8_t* arg, V& out) {
  const uint32_t index = Get16(arg), at = pose.ValueAt(index), kind = arg[4];
  if (arg[7] != 0 || Get(Host(pose.base, at)) == 0xFFFFFFFFu || kind > 2) return false;
  const uint32_t bone = pose.BoneAt(index);
  if (!bone) return false;
  const V v = LoadV(pose.base, at);
  out = kind == 1 ? Rotate(v, Conjugate(LoadV(pose.base, bone)))
                  : vsubq_f32(v, LoadV(pose.base, bone + (kind == 0 ? 16 : 32)));
  return true;
}

V RelativeComponent(PPCContext& ctx, const Pose& pose, const uint8_t* arg) {
  V v;
  if (!Relative(pose, arg, v)) return Zero();
  return SplatOf(arg[4] == 1 ? ToAngles(ctx, pose.base, v) : v, arg[6]);
}

void StoreComponent(PPCContext& ctx, const Pose& pose, const uint8_t* arg, V v) {
  const uint32_t at = pose.ValueAt(Get16(arg)), word = arg[6];
  uint32_t lanes[4];
  vst1q_u32(lanes, Bits(v));
  if (arg[5] != 1) return pose.StoreWord(at + 4 * word, lanes[3 - (((at + 4 * word) & 15) >> 2)]);
  uint32_t angles[4];
  vst1q_u32(angles, Bits(ToAngles(ctx, pose.base, LoadV(pose.base, at))));
  angles[3 - (word & 3)] = lanes[3 - (word & 3)];
  pose.Store(at, FromAngles(ctx, pose.base, FromBits(vld1q_u32(angles))));
}

void StoreAbsolute(const Pose& pose, const uint8_t* arg, V v) {
  const uint32_t index = Get16(arg), at = pose.ValueAt(index), bone = pose.BoneAt(index), kind = arg[4];
  if (!bone) return pose.Store(at, v);
  if (kind > 2) return;
  pose.Store(at, kind == 1 ? Rotate(v, LoadV(pose.base, bone))
                           : vaddq_f32(v, LoadV(pose.base, bone + (kind == 0 ? 16 : 32))));
}

V CallCurve(PPCContext& ctx, uint8_t* base, uint32_t curve, uint32_t slot, uint32_t data, uint32_t pose) {
  ctx.r3.u64 = ctx.r1.u32 + slot;
  ctx.r4.u64 = data;
  ctx.r5.u64 = pose;
  CallGuest(ctx, base, curve);
  return LoadV(base, ctx.r3.u32);
}

void AskFor(uint8_t* base, uint32_t from, uint32_t bytes) {
  const uint8_t* line = Host(base, from);
  for (const uint8_t* end = line + bytes; line < end; line += kLine) __builtin_prefetch(line);
}

#define GTAV_EXPR_NEXT goto* kPlaces[*ops++]

void Evaluate(PPCContext& ctx, uint8_t* base, Journal* journal) {
  static const void* const kPlaces[kOps] = {
      &&op_end, &&op_1,   &&op_2,  &&op_3,  &&op_4,  &&op_5,  &&op_6,  &&op_7,  &&op_8,  &&op_9,  &&op_10, &&op_11, &&op_end,
      &&op_end, &&op_14,  &&op_15, &&op_16, &&op_17, &&op_end, &&op_end, &&op_end, &&op_end, &&op_end, &&op_end, &&op_end,
      &&op_end, &&op_end, &&op_27, &&op_28, &&op_29, &&op_30, &&op_31, &&op_32, &&op_33, &&op_34, &&op_35, &&op_end,
      &&op_end, &&op_38,  &&op_39, &&op_40, &&op_end, &&op_42, &&op_43, &&op_44, &&op_45, &&op_46, &&op_47, &&op_48, &&op_49,
      &&op_50,  &&op_51,  &&op_end, &&op_53, &&op_54, &&op_55, &&op_56, &&op_57, &&op_58, &&op_59, &&op_60, &&op_61, &&op_62,
      &&op_63,  &&op_64,  &&op_65, &&op_66, &&op_67, &&op_68, &&op_69, &&op_70, &&op_71, &&op_72, &&op_73};
  const uint32_t expr = ctx.r3.u32, pose_at = ctx.r4.u32, caller_stack = ctx.r1.u32;
  const Pose pose = PoseOf(base, pose_at, journal);
  uint32_t data = expr + kHeader;
  uint32_t args = data + Get(Host(base, expr + 4));
  const uint8_t* ops = Host(base, args + Get(Host(base, expr + 8)));
  AskFor(base, data, kDataAhead);
  AskFor(base, args, kArgsAhead);
  ctx.r1.u64 = caller_stack - kFrame;
  Put(Host(base, ctx.r1.u32), caller_stack);
  ctx.fpscr.enableFlushMode();
  std::array<V, kStackDepth> stack;
  V* under = stack.data();
  V top = Zero();
  const auto push = [&](V v) {
    *++under = top;
    top = v;
  };
  const auto pop = [&] {
    const V v = top;
    top = *under--;
    return v;
  };
  const auto arg = [&] { return Host(base, args); };
  const auto take = [&](uint32_t bytes) {
    const uint8_t* a = Host(base, args);
    __builtin_prefetch(a + kArgsAhead);
    args += bytes;
    return a;
  };
  const auto skip = [&](const uint8_t* a) {
    data += Get(a);
    ops += Get(a + 8);
    args += Get(a + 4);
    AskFor(base, data, kDataAhead);
  };
  const auto curve = [&](uint32_t guest, uint32_t slot) {
    const uint32_t bytes = Get(Host(base, data));
    AskFor(base, data + kDataAhead, bytes);
    const V v = CallCurve(ctx, base, guest, slot, data, pose_at);
    data += bytes;
    return v;
  };
  GTAV_EXPR_NEXT;
op_1: pop(); GTAV_EXPR_NEXT;
op_2: *++under = top; GTAV_EXPR_NEXT;
op_3: push(Zero()); GTAV_EXPR_NEXT;
op_4: push(vdupq_n_f32(1.0f)); GTAV_EXPR_NEXT;
op_5: push(SplatWord(Get(take(4)))); GTAV_EXPR_NEXT;
op_6: push(PushValue(pose, take(8))); GTAV_EXPR_NEXT;
op_7: push(PushComponent(ctx, pose, take(8))); GTAV_EXPR_NEXT;
op_8: {
  V v = Identity();
  Relative(pose, take(8), v);
  push(v);
  GTAV_EXPR_NEXT;
}
op_9: push(RelativeComponent(ctx, pose, take(8))); GTAV_EXPR_NEXT;
op_10: {
  const World world = WorldOf(ctx, base, args, pose_at, 1);
  const uint32_t kind = take(8)[4];
  push(kind == 0 ? world.place : kind == 1 ? world.turn : Identity());
  GTAV_EXPR_NEXT;
}
op_11:
  push(LoadV(base, data));
  __builtin_prefetch(Host(base, data + kDataAhead));
  data += 16;
  GTAV_EXPR_NEXT;
op_14: data += 176; GTAV_EXPR_NEXT;
op_15: top = FromBits(vbicq_u32(Bits(top), vdupq_n_u32(0x80000000u))); GTAV_EXPR_NEXT;
op_16: top = vsubq_f32(Zero(), top); GTAV_EXPR_NEXT;
op_17: top = Reciprocal(top); GTAV_EXPR_NEXT;
op_27: top = Conjugate(top); GTAV_EXPR_NEXT;
op_28: top = vmulq_f32(top, top); GTAV_EXPR_NEXT;
op_29: top = vmulq_f32(top, LoadV(base, Rdata(0x8202, 0x07E0))); GTAV_EXPR_NEXT;
op_30: top = vmulq_f32(top, LoadV(base, Rdata(0x8201, 0x3970))); GTAV_EXPR_NEXT;
op_31: top = MinV(MaxV(top, Zero()), vdupq_n_f32(1.0f)); GTAV_EXPR_NEXT;
op_32: push(IsSet(pose, take(8))); GTAV_EXPR_NEXT;
op_33: top = FromAngles(ctx, base, top); GTAV_EXPR_NEXT;
op_34: top = ToAngles(ctx, base, top); GTAV_EXPR_NEXT;
op_35: {
  const World world = WorldOf(ctx, base, args, pose_at, 0);
  const uint32_t kind = take(8)[4];
  if (kind < 2) top = ToLocal(kind, top, world);
  GTAV_EXPR_NEXT;
}
op_38: pose.Store(pose.ValueAt(Get16(take(8))), pop()); GTAV_EXPR_NEXT;
op_39: StoreComponent(ctx, pose, take(8), pop()); GTAV_EXPR_NEXT;
op_40: StoreAbsolute(pose, take(8), pop()); GTAV_EXPR_NEXT;
op_42: {
  const World world = WorldOf(ctx, base, args, pose_at, 0);
  const uint8_t* a = take(8);
  const V v = pop();
  if (a[4] < 2) pose.Store(pose.ValueAt(Get16(a)), ToLocal(a[4], v, world));
  GTAV_EXPR_NEXT;
}
op_43: skip(arg()); args += 12; GTAV_EXPR_NEXT;
op_44: if (vminvq_u32(vceqq_f32(top, Zero())) != 0) skip(arg()); args += 12; GTAV_EXPR_NEXT;
op_45: if (vminvq_u32(vceqq_f32(top, Zero())) == 0) skip(arg()); args += 12; GTAV_EXPR_NEXT;
op_46: top = vaddq_f32(*under--, top); GTAV_EXPR_NEXT;
op_47: top = vsubq_f32(*under--, top); GTAV_EXPR_NEXT;
op_48: top = vmulq_f32(*under--, top); GTAV_EXPR_NEXT;
op_49: top = MinV(*under--, top); GTAV_EXPR_NEXT;
op_50: top = MaxV(*under--, top); GTAV_EXPR_NEXT;
op_51: top = Rotate(top, *under--); GTAV_EXPR_NEXT;
op_53: top = FromBits(vcgtq_f32(*under--, top)); GTAV_EXPR_NEXT;
op_54: top = FromBits(vcgtq_f32(top, *under--)); GTAV_EXPR_NEXT;
op_55: top = FromBits(vcgeq_f32(*under--, top)); GTAV_EXPR_NEXT;
op_56: top = FromBits(vcgeq_f32(top, *under--)); GTAV_EXPR_NEXT;
op_57: under -= 2; top = MinV(MaxV(under[1], under[2]), top); GTAV_EXPR_NEXT;
op_58: under -= 2; top = MulAdd(vsubq_f32(top, under[2]), under[1], under[2]); GTAV_EXPR_NEXT;
op_59: under -= 2; top = MulAdd(under[1], under[2], top); GTAV_EXPR_NEXT;
op_60: {
  under -= 2;
  const V a = under[1], b = under[2];
  const V to = vbslq_f32(vcgtq_f32(Zero(), Dot(a, b)), vsubq_f32(Zero(), b), b);
  top = Normalized(MulAdd(vsubq_f32(to, a), top, a));
  GTAV_EXPR_NEXT;
}
op_61: {
  under -= 2;
  const uint32x4_t inner = vzip2q_u32(Bits(top), Bits(under[1]));
  top = FromBits(vzip2q_u32(Bits(under[2]), inner));
  GTAV_EXPR_NEXT;
}
op_62: {
  under -= 2;
  ctx.r3.u64 = ctx.r1.u32 + kBlendSlot;
  ctx.r4.u64 = data;
  Call(ctx, base, Rdata(0x8342, 0x06A8), under[1], under[2], top);
  top = LoadV(base, ctx.r3.u32);
  data += 32;
  GTAV_EXPR_NEXT;
}
op_63: push(SplatWord(Get(Host(base, pose_at + 52)))); GTAV_EXPR_NEXT;
op_64: top = Rotate(Conjugate(top), Rotate(WithoutW(*under--), top)); GTAV_EXPR_NEXT;
op_65: top = FromBits(veorq_u32(Bits(*under--), Bits(top))); GTAV_EXPR_NEXT;
op_66: {
  const uint32_t index = Get(take(8) + 4);
  push(index < pose.variable_count ? LoadV(base, pose.variables + index * 16) : Zero());
  GTAV_EXPR_NEXT;
}
op_67: {
  const uint32_t index = Get(take(8) + 4);
  const V v = pop();
  if (index < pose.variable_count) pose.Store(pose.variables + index * 16, v);
  GTAV_EXPR_NEXT;
}
op_68: push(curve(Rdata(0x8341, 0xDAA0), 432)); GTAV_EXPR_NEXT;
op_69: push(curve(Rdata(0x8342, 0x0D18), 464)); GTAV_EXPR_NEXT;
op_70: push(SplatWord(Get(Host(base, pose_at + 56)))); GTAV_EXPR_NEXT;
op_71: push(Identity()); GTAV_EXPR_NEXT;
op_72: top = FromBits(vceqq_f32(*under--, top)); GTAV_EXPR_NEXT;
op_73: top = FromBits(vmvnq_u32(vceqq_f32(*under--, top))); GTAV_EXPR_NEXT;
op_end: ctx.r1.u64 = caller_stack;
}

#undef GTAV_EXPR_NEXT

std::atomic<uint64_t> g_native{0}, g_original{0}, g_checks{0}, g_mismatches{0}, g_native_ns{0}, g_original_ns{0},
    g_scan_ns{0};

template <class Body>
uint64_t Time(Body body) {
  const auto from = std::chrono::steady_clock::now();
  body();
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - from).count());
}

void Undo(uint8_t* base, const Journal& journal) {
  for (uint32_t i = journal.count; i-- > 0;)
    std::memcpy(Host(base, journal.writes[i].at), journal.writes[i].before.data(), 16);
}

struct Region {
  uint32_t at, bytes;
  std::vector<uint8_t> copy;

  void Keep(uint8_t* base) { copy.assign(Host(base, at), Host(base, at) + bytes); }

  uint32_t Differs(uint8_t* base) const {
    const uint8_t* now = Host(base, at);
    for (uint32_t i = 0; i < bytes; i += 16)
      if (std::memcmp(copy.data() + i, now + i, 16) != 0) return at + i;
    return 0;
  }
};

void KeepWritten(uint8_t* base, const Pose& pose, const Journal& journal, std::array<Region, 2>& regions) {
  regions[0].at = pose.variables;
  regions[0].bytes = pose.variable_count * 16;
  regions[1].at = pose.values & ~15u;
  regions[1].bytes = 0;
  for (uint32_t i = 0; i < journal.count; ++i) {
    const uint32_t from = journal.writes[i].at - regions[1].at;
    if (from < kValuesMost) regions[1].bytes = std::max(regions[1].bytes, from + 16);
  }
  for (Region& r : regions) r.Keep(base);
}

void Check(PPCContext& ctx, uint8_t* base) {
  thread_local Journal journal;
  thread_local std::array<Region, 2> regions;
  const PPCContext entry = ctx;
  bool covered = false;
  const uint64_t scan = Time([&] { covered = Covered(base, entry.r3.u32); });
  uint64_t native = scan;
  if (covered) {
    journal.count = 0;
    journal.full = false;
    ctx = entry;
    Evaluate(ctx, base, &journal);
    const uint32_t stack = ctx.r1.u32;
    KeepWritten(base, PoseOf(base, entry.r4.u32, nullptr), journal, regions);
    Undo(base, journal);
    ctx = entry;
    native += Time([&] { Evaluate(ctx, base, nullptr); });
    Undo(base, journal);
    ctx = entry;
    const uint64_t original = Time([&] { Original(ctx, base); });
    g_original_ns.fetch_add(original, std::memory_order_relaxed);
    const uint32_t variable = regions[0].Differs(base), value = regions[1].Differs(base);
    if ((variable || value || journal.full || stack != ctx.r1.u32) && g_mismatches.fetch_add(1, std::memory_order_relaxed) < 32)
      REXLOG_WARN("[nr-expr] MISMATCH: expression {:08X}, variable at {:08X}, value at {:08X}, {} writes, journal full {}",
                  entry.r3.u32, variable, value, journal.count, journal.full);
  } else {
    const uint64_t original = Time([&] { Original(ctx, base); });
    g_original_ns.fetch_add(original, std::memory_order_relaxed);
    native += original;
  }
  g_native_ns.fetch_add(native, std::memory_order_relaxed);
  g_scan_ns.fetch_add(scan, std::memory_order_relaxed);
  (covered ? g_native : g_original).fetch_add(1, std::memory_order_relaxed);
  const uint64_t n = g_checks.fetch_add(1, std::memory_order_relaxed) + 1;
  if ((n & (n - 1)) != 0 && n % 32768 != 0) return;
  const auto mean = [n](const std::atomic<uint64_t>& ns) { return double(ns.load(std::memory_order_relaxed)) / double(n); };
  REXLOG_INFO("[nr-expr] {} checked, {} mismatches; {} covered, {} left to the original; an expression: native {:.0f} ns with "
              "the {:.0f} ns look at its operations, original {:.0f} ns", n, g_mismatches.load(std::memory_order_relaxed),
              g_native.load(std::memory_order_relaxed), g_original.load(std::memory_order_relaxed), mean(g_native_ns),
              mean(g_scan_ns), mean(g_original_ns));
}

bool EvaluateCovered(PPCContext& ctx, uint8_t* base) {
  if (!Covered(base, ctx.r3.u32)) return false;
  Evaluate(ctx, base, nullptr);
  return true;
}

bool CheckNow() {
  const int32_t every = REXCVAR_GET(gtav_nr_expr_check);
  thread_local uint32_t tick = 0;
  return every > 0 && ++tick % uint32_t(every) == 0;
}
#endif

}  // namespace

namespace gtav {
bool TryNative834260A0(PPCContext& ctx, uint8_t* base) {
  static const bool census = REXCVAR_GET(gtav_diag_expr_ops);
  if (census) CountOps(base, ctx.r3.u32);
#if defined(__aarch64__)
  if (REXCVAR_GET(gtav_native_rewrites) && REXCVAR_GET(gtav_nr_expr)) {
    if (CheckNow()) [[unlikely]] {
      Check(ctx, base);
      return true;
    }
    if (REXCVAR_GET(gtav_nr_race)) [[unlikely]] {
      static Race race{"animation expression", "the copy", Race::kThread};
      return race.Run(ctx, base, sub_834260A0, EvaluateCovered);
    }
    return EvaluateCovered(ctx, base);
  }
#endif
  return false;
}
}  // namespace gtav

namespace {
void Original(PPCContext& ctx, uint8_t* base) {
  __imp__sub_834260A0(ctx, base);
}
}  // namespace

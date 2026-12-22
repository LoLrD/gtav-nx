#include "gtav_guest.h"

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
constexpr uint32_t kStackDepth = 256;
constexpr uint32_t kWrites = 512;
constexpr uint32_t kMaxOps = 1024;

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
  std::array<uint8_t, 16> before, after;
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

  void Store(uint32_t at, V v) const {
    at &= ~15u;
    uint8_t* to = Host(base, at);
    const bool log = journal && journal->count < kWrites;
    if (journal && !log) journal->full = true;
    if (log) std::memcpy(journal->writes[journal->count].before.data(), to, 16);
    const uint8x16_t bytes = vrev64q_u8(vreinterpretq_u8_f32(v));
    vst1q_u8(to, vextq_u8(bytes, bytes, 8));
    Mark(base, at, 16);
    if (log) {
      journal->writes[journal->count].at = at;
      ++journal->count;
    }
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

int32_t ArgumentBytes(uint32_t op, const uint8_t* arg) {
  switch (op) {
    case 1: case 2: case 3: case 4: case 11: case 14: case 15: case 16: case 27: case 28: case 29: case 30: case 31:
    case 46: case 47: case 48: case 49: case 50: case 51: case 53: case 54: case 55: case 56: case 57: case 58:
    case 59: case 61: case 63: case 65: case 68: case 69: case 70: case 71: case 72: case 73:
      return 0;
    case 5:
      return 4;
    case 6: case 8: case 38: case 40: case 66: case 67:
      return 8;
    case 7:
      return arg[4] == 1 || arg[5] == 1 ? -1 : 8;
    case 9:
      return arg[4] == 1 ? -1 : 8;
    case 43: case 44: case 45:
      return 12;
    default:
      return -1;
  }
}

int32_t StackChange(uint32_t op) {
  switch (op) {
    case 1: case 38: case 40: case 67: case 46: case 47: case 48: case 49: case 50: case 51: case 53: case 54:
    case 55: case 56: case 65: case 72: case 73:
      return -1;
    case 57: case 58: case 59: case 61:
      return -2;
    case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 9: case 11: case 63: case 66: case 68: case 69:
    case 70: case 71:
      return 1;
    default:
      return 0;
  }
}

bool Ends(uint32_t op) { return op == 0 || op == 12 || op == 13; }

bool Covered(uint8_t* base, uint32_t expr) {
  const uint32_t count = Get16(Host(base, expr + 12));
  if (count == 0 || count > kMaxOps) return false;
  const uint32_t args = expr + kHeader + Get(Host(base, expr + 4));
  const uint8_t* ops = Host(base, args + Get(Host(base, expr + 8)));
  thread_local std::array<int32_t, kMaxOps + 1> target_args, target_depth;
  std::fill_n(target_args.begin(), count + 1, -1);
  int32_t at = 0, depth = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t op = ops[i];
    if (target_args[i] >= 0 && (target_args[i] != at || target_depth[i] != depth)) return false;
    if (Ends(op)) return i + 1 == count;
    const uint8_t* arg = Host(base, args + at);
    const int32_t size = ArgumentBytes(op, arg);
    if (size < 0) return false;
    if (op >= 43 && op <= 45) {
      const uint32_t skip = Get(arg + 8), to = i + 1 + skip;
      if (skip > kMaxOps || to >= count) return false;
      const int32_t next = at + int32_t(Get(arg + 4)) + 12;
      if (target_args[to] >= 0 && target_args[to] != next) return false;
      target_args[to] = next;
      target_depth[to] = depth;
    }
    at += size;
    depth += StackChange(op);
    if (depth < 0 || depth >= int32_t(kStackDepth) - 1) return false;
  }
  return false;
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

V PushComponent(const Pose& pose, const uint8_t* arg) {
  const uint32_t index = Get16(arg), word = arg[6];
  if (arg[7] == 0) {
    const uint32_t bits = Get(Host(pose.base, pose.ValueAt(index) + 4 * word));
    if (bits != 0xFFFFFFFFu) return SplatWord(bits);
  }
  const uint32_t bone = arg[4] <= 2 ? pose.BoneAt(index) : 0;
  return bone ? BoneWord(pose, bone, word + (arg[4] == 0 ? 4 : 8)) : Zero();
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

void Evaluate(PPCContext& ctx, uint8_t* base, Journal* journal) {
  const uint32_t expr = ctx.r3.u32, pose_at = ctx.r4.u32, caller_stack = ctx.r1.u32;
  const Pose pose = PoseOf(base, pose_at, journal);
  uint32_t data = expr + kHeader;
  uint32_t args = data + Get(Host(base, expr + 4));
  const uint8_t* ops = Host(base, args + Get(Host(base, expr + 8)));
  ctx.r1.u64 = caller_stack - kFrame;
  Put(Host(base, ctx.r1.u32), caller_stack);
  ctx.fpscr.enableFlushMode();
  std::array<V, kStackDepth> stack;
  V* top = stack.data();
  const uint32x4_t sign = vdupq_n_u32(0x80000000u);
  for (;;) {
    const uint32_t op = *ops++;
    const uint8_t* arg = Host(base, args);
    switch (op) {
      case 1: --top; break;
      case 2: top[1] = top[0]; ++top; break;
      case 3: *++top = Zero(); break;
      case 4: *++top = vdupq_n_f32(1.0f); break;
      case 5: *++top = SplatWord(Get(arg)); args += 4; break;
      case 6: *++top = PushValue(pose, arg); args += 8; break;
      case 7: *++top = PushComponent(pose, arg); args += 8; break;
      case 8: {
        V v = Identity();
        Relative(pose, arg, v);
        *++top = v;
        args += 8;
        break;
      }
      case 9: {
        V v;
        *++top = Relative(pose, arg, v) ? SplatOf(v, arg[6]) : Zero();
        args += 8;
        break;
      }
      case 11: *++top = LoadV(base, data); data += 16; break;
      case 14: data += 176; break;
      case 15: *top = FromBits(vbicq_u32(Bits(*top), sign)); break;
      case 16: *top = vsubq_f32(Zero(), *top); break;
      case 27: *top = Conjugate(*top); break;
      case 28: *top = vmulq_f32(*top, *top); break;
      case 29: *top = vmulq_f32(*top, LoadV(base, Rdata(0x8202, 0x07E0))); break;
      case 30: *top = vmulq_f32(*top, LoadV(base, Rdata(0x8201, 0x3970))); break;
      case 31: *top = MinV(MaxV(*top, Zero()), vdupq_n_f32(1.0f)); break;
      case 38: pose.Store(pose.ValueAt(Get16(arg)), *top--); args += 8; break;
      case 40: StoreAbsolute(pose, arg, *top--); args += 8; break;
      case 43: data += Get(arg); ops += Get(arg + 8); args += Get(arg + 4) + 12; break;
      case 44: case 45: {
        const bool all = vminvq_u32(vceqq_f32(*top, Zero())) != 0;
        if (all == (op == 44)) {
          data += Get(arg);
          ops += Get(arg + 8);
          args += Get(arg + 4);
        }
        args += 12;
        break;
      }
      case 46: --top; top[0] = vaddq_f32(top[0], top[1]); break;
      case 47: --top; top[0] = vsubq_f32(top[0], top[1]); break;
      case 48: --top; top[0] = vmulq_f32(top[0], top[1]); break;
      case 49: --top; top[0] = MinV(top[0], top[1]); break;
      case 50: --top; top[0] = MaxV(top[0], top[1]); break;
      case 51: --top; top[0] = Rotate(top[1], top[0]); break;
      case 53: --top; top[0] = FromBits(vcgtq_f32(top[0], top[1])); break;
      case 54: --top; top[0] = FromBits(vcgtq_f32(top[1], top[0])); break;
      case 55: --top; top[0] = FromBits(vcgeq_f32(top[0], top[1])); break;
      case 56: --top; top[0] = FromBits(vcgeq_f32(top[1], top[0])); break;
      case 57: top -= 2; top[0] = MinV(MaxV(top[0], top[1]), top[2]); break;
      case 58: top -= 2; top[0] = MulAdd(vsubq_f32(top[2], top[1]), top[0], top[1]); break;
      case 59: top -= 2; top[0] = MulAdd(top[0], top[1], top[2]); break;
      case 61: {
        top -= 2;
        const uint32x4_t inner = vzip2q_u32(Bits(top[2]), Bits(top[0]));
        top[0] = FromBits(vzip2q_u32(Bits(top[1]), inner));
        break;
      }
      case 63: *++top = SplatWord(Get(Host(base, pose_at + 52))); break;
      case 65: --top; top[0] = FromBits(veorq_u32(Bits(top[0]), Bits(top[1]))); break;
      case 66: {
        const uint32_t index = Get(arg + 4);
        *++top = index < pose.variable_count ? LoadV(base, pose.variables + index * 16) : Zero();
        args += 8;
        break;
      }
      case 67: {
        const uint32_t index = Get(arg + 4);
        if (index < pose.variable_count) pose.Store(pose.variables + index * 16, *top);
        --top;
        args += 8;
        break;
      }
      case 68: *++top = CallCurve(ctx, base, Rdata(0x8341, 0xDAA0), 432, data, pose_at); data += Get(Host(base, data)); break;
      case 69: *++top = CallCurve(ctx, base, Rdata(0x8342, 0x0D18), 464, data, pose_at); data += Get(Host(base, data)); break;
      case 70: *++top = SplatWord(Get(Host(base, pose_at + 56))); break;
      case 71: *++top = Identity(); break;
      case 72: --top; top[0] = FromBits(vceqq_f32(top[0], top[1])); break;
      case 73: --top; top[0] = FromBits(vmvnq_u32(vceqq_f32(top[0], top[1]))); break;
      default: ctx.r1.u64 = caller_stack; return;
    }
  }
}

std::atomic<uint64_t> g_native{0}, g_original{0}, g_checks{0}, g_mismatches{0}, g_native_ns{0}, g_original_ns{0};

uint64_t Since(std::chrono::steady_clock::time_point from) {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - from).count());
}

void Check(PPCContext& ctx, uint8_t* base) {
  thread_local Journal journal;
  journal.count = 0;
  journal.full = false;
  PPCContext mine = ctx;
  const auto native_from = std::chrono::steady_clock::now();
  Evaluate(mine, base, &journal);
  g_native_ns.fetch_add(Since(native_from), std::memory_order_relaxed);
  for (uint32_t i = journal.count; i-- > 0;) {
    Write& w = journal.writes[i];
    std::memcpy(w.after.data(), Host(base, w.at), 16);
    std::memcpy(Host(base, w.at), w.before.data(), 16);
  }
  const auto original_from = std::chrono::steady_clock::now();
  Original(ctx, base);
  g_original_ns.fetch_add(Since(original_from), std::memory_order_relaxed);
  uint32_t differ = 0, first = 0;
  for (uint32_t i = 0; i < journal.count; ++i) {
    const Write& w = journal.writes[i];
    bool last = true;
    for (uint32_t k = i + 1; k < journal.count && last; ++k) last = journal.writes[k].at != w.at;
    if (!last || std::memcmp(w.after.data(), Host(base, w.at), 16) == 0) continue;
    if (!differ++) first = w.at;
  }
  const uint64_t n = g_checks.fetch_add(1, std::memory_order_relaxed) + 1;
  if (differ || journal.full || mine.r1.u64 != ctx.r1.u64) {
    if (g_mismatches.fetch_add(1, std::memory_order_relaxed) < 32)
      REXLOG_WARN("[nr-expr] MISMATCH: {} of {} writes differ, the first at {:08X}, journal full {}", differ, journal.count,
                  first, journal.full);
  }
  if ((n & (n - 1)) == 0)
    REXLOG_INFO("[nr-expr] {} checked, {} mismatches; {} evaluated natively, {} left to the original; native {:.0f} ns, "
                "original {:.0f} ns an expression", n, g_mismatches.load(std::memory_order_relaxed),
                g_native.load(std::memory_order_relaxed), g_original.load(std::memory_order_relaxed),
                double(g_native_ns.load(std::memory_order_relaxed)) / double(n),
                double(g_original_ns.load(std::memory_order_relaxed)) / double(n));
}

bool CheckNow() {
  const int32_t every = REXCVAR_GET(gtav_nr_expr_check);
  thread_local uint32_t tick = 0;
  return every > 0 && ++tick % uint32_t(every) == 0;
}
#endif

}  // namespace

REX_HOOK_RAW(sub_834260A0) {
  static const bool census = REXCVAR_GET(gtav_diag_expr_ops);
  if (census) CountOps(base, ctx.r3.u32);
#if defined(__aarch64__)
  if (REXCVAR_GET(gtav_native_rewrites) && REXCVAR_GET(gtav_nr_expr)) {
    if (Covered(base, ctx.r3.u32)) {
      g_native.fetch_add(1, std::memory_order_relaxed);
      if (CheckNow()) [[unlikely]]
        Check(ctx, base);
      else
        Evaluate(ctx, base, nullptr);
      return;
    }
    g_original.fetch_add(1, std::memory_order_relaxed);
  }
#endif
  Original(ctx, base);
}

namespace {
void Original(PPCContext& ctx, uint8_t* base) {
  __imp__sub_834260A0(ctx, base);
}
}  // namespace

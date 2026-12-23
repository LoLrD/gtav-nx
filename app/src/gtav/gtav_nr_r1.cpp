#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <atomic>
#include <cstdint>
#include <cstring>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DEFINE_BOOL(gtav_nr_833cf8a0, false, "GTAV",
                    "Native step of the physics octree iterator: node lookup and handler dispatch");
REXCVAR_DEFINE_INT32(gtav_nr_r1_check, 0, "GTAV", "Check every Nth native R1 dispatch (0 = off)");

REX_EXTERN(__imp__sub_833CF8A0);
REX_EXTERN(__imp__sub_833A0858);
REX_EXTERN(__imp__sub_833CF570);
REX_EXTERN(sub_833CF728);

#if defined(__aarch64__)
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
}  // namespace gtav

#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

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

}  // namespace

REX_HOOK_RAW(sub_834260A0) {
  static const bool census = REXCVAR_GET(gtav_diag_expr_ops);
  if (census) CountOps(base, ctx.r3.u32);
  __imp__sub_834260A0(ctx, base);
}

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/xthread.h>

#include <atomic>
#include <chrono>
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_diag_traversal_polls, false, "GTAV",
                    "Diagnostics: the guest's polling waits for scene jobs (sub_83585010, the object's pending count) and "
                    "for scene traversal (sub_83587B50), and every sysIpcYield (sub_832163E8) and sysIpcSleep "
                    "(sub_832163F0) timed by caller and by thread (the main thread or another), logged every 10 s as "
                    "[polls]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_83585010);
REX_EXTERN(__imp__sub_83587B50);
REX_EXTERN(__imp__sub_832163E8);
REX_EXTERN(__imp__sub_832163F0);

namespace {

using Clock = std::chrono::steady_clock;

enum Site : int { kJobs, kTraversal, kElsewhere, kSites };

struct Bucket {
  std::atomic<uint64_t> calls{0}, ns{0};
};

struct Stats {
  Bucket waits[2][2];
  Bucket yields[2][kSites];
  Bucket sleeps[2][2];
  std::atomic<int64_t> logged_at{0};
} g_polls;

thread_local int t_site = kElsewhere;

bool On() {
  static const bool on = REXCVAR_GET(gtav_diag_traversal_polls);
  return on;
}

int Who() {
  thread_local const int who = [] {
    const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
    return thread && thread->main_thread() ? 0 : 1;
  }();
  return who;
}

void Add(Bucket& bucket, Clock::time_point from) {
  bucket.calls.fetch_add(1, std::memory_order_relaxed);
  bucket.ns.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - from).count()),
                      std::memory_order_relaxed);
}

struct Taken {
  uint64_t calls;
  double ms;
};

Taken Take(Bucket& bucket) {
  return {bucket.calls.exchange(0, std::memory_order_relaxed),
          double(bucket.ns.exchange(0, std::memory_order_relaxed)) / 1e6};
}

void LogPolls() {
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count();
  int64_t last = g_polls.logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_polls.logged_at.compare_exchange_strong(last, now))
    return;
  if (!last)
    return;
  for (int who = 0; who < 2; ++who) {
    const Taken jobs = Take(g_polls.waits[who][kJobs]), traversal = Take(g_polls.waits[who][kTraversal]);
    const Taken in_jobs = Take(g_polls.yields[who][kJobs]), in_traversal = Take(g_polls.yields[who][kTraversal]);
    const Taken elsewhere = Take(g_polls.yields[who][kElsewhere]);
    const Taken zero = Take(g_polls.sleeps[who][0]), longer = Take(g_polls.sleeps[who][1]);
    REXLOG_INFO("[polls] 10 s, {}: scene job waits (sub_83585010) {} calls {:.1f} ms, {} yields {:.1f} ms in them; "
                "traversal waits (sub_83587B50) {} calls {:.1f} ms, {} yields {:.1f} ms in them; sysIpcYield "
                "elsewhere {} calls {:.1f} ms; sysIpcSleep(0) {} calls {:.1f} ms, sysIpcSleep(1+ ms) {} calls {:.1f} "
                "ms (gtav_diag_traversal_polls)",
                who ? "other threads" : "the main thread", jobs.calls, jobs.ms, in_jobs.calls, in_jobs.ms,
                traversal.calls, traversal.ms, in_traversal.calls, in_traversal.ms, elsewhere.calls, elsewhere.ms,
                zero.calls, zero.ms, longer.calls, longer.ms);
  }
}

void TimedWait(int site, PPCContext& ctx, uint8_t* base, void (*wait)(PPCContext&, uint8_t*)) {
  const int outer = t_site;
  t_site = site;
  const Clock::time_point from = Clock::now();
  wait(ctx, base);
  Add(g_polls.waits[Who()][site], from);
  t_site = outer;
  LogPolls();
}

}  // namespace

REX_HOOK_RAW(sub_83585010) {
  if (!On())
    return __imp__sub_83585010(ctx, base);
  TimedWait(kJobs, ctx, base, __imp__sub_83585010);
}

REX_HOOK_RAW(sub_83587B50) {
  if (!On())
    return __imp__sub_83587B50(ctx, base);
  TimedWait(kTraversal, ctx, base, __imp__sub_83587B50);
}

REX_HOOK_RAW(sub_832163E8) {
  if (!On())
    return __imp__sub_832163E8(ctx, base);
  const Clock::time_point from = Clock::now();
  __imp__sub_832163E8(ctx, base);
  Add(g_polls.yields[Who()][t_site], from);
}

REX_HOOK_RAW(sub_832163F0) {
  if (!On())
    return __imp__sub_832163F0(ctx, base);
  const int longer = ctx.r3.u32 ? 1 : 0;
  const Clock::time_point from = Clock::now();
  __imp__sub_832163F0(ctx, base);
  Add(g_polls.sleeps[Who()][longer], from);
  LogPolls();
}

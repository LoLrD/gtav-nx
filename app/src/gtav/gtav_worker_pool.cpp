#include "gtav_worker_pool.h"
#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

REXCVAR_DEFINE_INT32(gtav_pool_wake_queued, 0, "GTAV",
                     "Wake as many idle workers of the game's job pool as jobs are queued past the awake ones: 0 = the "
                     "game's own rule, 1 = for the main thread's jobs, 2 = for every thread's");
REXCVAR_DEFINE_BOOL(gtav_diag_pool_jobs, false, "GTAV",
                    "Diagnostics: when the job pool's jobs are queued, taken and finished, and what the main thread's "
                    "waits for them are made of, logged every 10 s as [pool-jobs] and [pool-waits]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_8321D180);
REX_EXTERN(__imp__sub_8321CF20);
REX_EXTERN(__imp__sub_83216200);
REX_EXTERN(__imp__sub_8321CEE0);
REX_EXTERN(__imp__sub_8321E5A8);
REX_EXTERN(__imp__sub_8378F988);

namespace {
using namespace gtav::guest;
using gtav::PoolWait;

constexpr uint32_t Data(uint32_t high, uint32_t low) { return (high << 16) + low; }

constexpr uint32_t kPool = Data(0x83D2, 0x7D60);
constexpr uint32_t kQueued = 0x8020;
constexpr uint32_t kAwake = 0x8024;
constexpr uint32_t kEvents = 0x802C;
constexpr uint32_t kWorkers = 4;
constexpr uint32_t kAllAwake = (1u << kWorkers) - 1;

constexpr uint32_t kRing = 1024;
constexpr uint32_t kPushSlots = 4096;
constexpr uint32_t kFunctions = 64;
constexpr int64_t kPacketEndNs = 500000;

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool On() {
  static const bool on = REXCVAR_GET(gtav_diag_pool_jobs);
  return on;
}

bool OnMain() {
  thread_local const bool main = [] {
    const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
    return thread && thread->main_thread();
  }();
  return main;
}

struct Job {
  uint32_t function;
  int64_t pushed, taken, done;
};

struct Worker {
  std::array<Job, kRing> jobs;
  std::atomic<uint64_t> count{0};
};

struct PushSlot {
  std::atomic<uint32_t> entry{0};
  std::atomic<int64_t> at{0};
};

struct FunctionStat {
  std::atomic<uint32_t> function{0};
  std::atomic<uint64_t> jobs{0}, run_ns{0}, longest_ns{0}, delay_ns{0}, waited_ns{0};
};

struct WaitStat {
  std::atomic<uint64_t> waits{0}, total_ns{0}, unqueued_ns{0}, queued_ns{0}, running_ns{0}, wake_ns{0}, unknown_ns{0},
      queued_while_idle_ns{0};
};

std::array<Worker, kWorkers> g_workers;
std::atomic<uint32_t> g_worker_count{0};
std::array<PushSlot, kPushSlots> g_pushes;
std::array<FunctionStat, kFunctions> g_functions;
std::array<WaitStat, size_t(PoolWait::kKinds)> g_waits;
std::atomic<uint64_t> g_main_pushes{0}, g_other_pushes{0}, g_added_wakes{0};
std::atomic<int64_t> g_logged_at{0};

thread_local Worker* t_worker = nullptr;
thread_local Job t_job{};

void AddMax(std::atomic<uint64_t>& most, uint64_t v) {
  uint64_t seen = most.load(std::memory_order_relaxed);
  while (v > seen && !most.compare_exchange_weak(seen, v, std::memory_order_relaxed)) {
  }
}

FunctionStat* StatOf(uint32_t function) {
  for (uint32_t k = 0; k < kFunctions; ++k) {
    FunctionStat& s = g_functions[((function >> 3) + k) % kFunctions];
    uint32_t seen = s.function.load(std::memory_order_relaxed);
    if (seen == 0 && s.function.compare_exchange_strong(seen, function, std::memory_order_relaxed)) return &s;
    if (seen == function) return &s;
  }
  return nullptr;
}

PushSlot& SlotOf(uint32_t entry) { return g_pushes[(entry >> 5) % kPushSlots]; }

void NotePush(uint32_t entry) {
  PushSlot& slot = SlotOf(entry);
  slot.at.store(Now(), std::memory_order_relaxed);
  slot.entry.store(entry, std::memory_order_release);
  (OnMain() ? g_main_pushes : g_other_pushes).fetch_add(1, std::memory_order_relaxed);
}

void FinishJob() {
  if (!t_job.function) return;
  t_job.done = Now();
  const uint64_t run = uint64_t(t_job.done - t_job.taken);
  if (FunctionStat* s = StatOf(t_job.function)) {
    s->jobs.fetch_add(1, std::memory_order_relaxed);
    s->run_ns.fetch_add(run, std::memory_order_relaxed);
    AddMax(s->longest_ns, run);
    if (t_job.pushed) s->delay_ns.fetch_add(uint64_t(t_job.taken - t_job.pushed), std::memory_order_relaxed);
  }
  const uint64_t n = t_worker->count.load(std::memory_order_relaxed);
  t_worker->jobs[n % kRing] = t_job;
  t_worker->count.store(n + 1, std::memory_order_release);
  t_job.function = 0;
}

void TakeJob(uint8_t* base, uint32_t entry) {
  if (!entry) return;
  const PushSlot& slot = SlotOf(entry);
  t_job = {Get(Host(base, entry + 48)),
           slot.entry.load(std::memory_order_acquire) == entry ? slot.at.load(std::memory_order_relaxed) : 0, Now(), 0};
}

void LogPool() {
  const int64_t now = Now() / 1000000000;
  int64_t last = g_logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_logged_at.compare_exchange_strong(last, now) || !last) return;
  const auto take = [](std::atomic<uint64_t>& v) { return v.exchange(0, std::memory_order_relaxed); };
  const auto ms = [&](std::atomic<uint64_t>& v) { return double(take(v)) / 1e6; };
  static constexpr const char* kNames[] = {"scene jobs", "job packets", "the task manager's single tasks", "the task manager's task groups"};
  for (size_t k = 0; k < g_waits.size(); ++k) {
    WaitStat& w = g_waits[k];
    const uint64_t n = take(w.waits);
    const double total = ms(w.total_ns), unqueued = ms(w.unqueued_ns), queued = ms(w.queued_ns);
    const double idle = ms(w.queued_while_idle_ns), running = ms(w.running_ns), wake = ms(w.wake_ns);
    const double unknown = ms(w.unknown_ns);
    REXLOG_INFO("[pool-waits] 10 s, the main thread's waits for {}: {} waits {:.1f} ms; by the last job: not queued yet "
                "{:.1f}, queued and not taken {:.1f} ({:.1f} with a worker asleep), running {:.1f}, finished and the main "
                "thread not running {:.1f}, ended by something other than the pool's jobs {:.1f} ms",
                kNames[k], n, total, unqueued, queued, idle, running, wake, unknown);
  }
  std::vector<std::pair<double, std::string>> lines;
  for (FunctionStat& s : g_functions) {
    const uint32_t function = s.function.load(std::memory_order_relaxed);
    const uint64_t jobs = take(s.jobs);
    const double run = ms(s.run_ns), longest = ms(s.longest_ns), delay = ms(s.delay_ns), waited = ms(s.waited_ns);
    if (function && jobs)
      lines.emplace_back(run, fmt::format(" {:08X} {} jobs {:.1f} ms, longest {:.2f}, taken after {:.3f}, last of a wait "
                                          "{:.1f} ms;", function, jobs, run, longest, delay / double(jobs), waited));
  }
  std::sort(lines.rbegin(), lines.rend());
  std::string all;
  for (const auto& [run, line] : lines) all += line;
  REXLOG_INFO("[pool-jobs] 10 s, {} pushes by the main thread, {} by others, {} added wakes (gtav_pool_wake_queued {}); by "
              "function:{}", take(g_main_pushes), take(g_other_pushes), take(g_added_wakes),
              REXCVAR_GET(gtav_pool_wake_queued), all);
}

void EndWait(PoolWait kind, int64_t from) {
  const int64_t to = Now();
  WaitStat& w = g_waits[size_t(kind)];
  w.waits.fetch_add(1, std::memory_order_relaxed);
  w.total_ns.fetch_add(uint64_t(to - from), std::memory_order_relaxed);
  Job last{};
  const bool pool_jobs = kind == PoolWait::kScene || kind == PoolWait::kPacket;
  const uint32_t workers = pool_jobs ? std::min(g_worker_count.load(std::memory_order_acquire), kWorkers) : 0;
  for (uint32_t i = 0; i < workers; ++i) {
    const uint64_t n = g_workers[i].count.load(std::memory_order_acquire);
    for (uint64_t k = n; k-- > 0 && n - k < kRing / 2;) {
      const Job& job = g_workers[i].jobs[k % kRing];
      if (job.done < from) break;
      if (job.done <= to && job.done > last.done) last = job;
    }
  }
  if (!last.function || (kind == PoolWait::kPacket && to - last.done > kPacketEndNs)) {
    w.unknown_ns.fetch_add(uint64_t(to - from), std::memory_order_relaxed);
    LogPool();
    return;
  }
  const int64_t pushed = std::clamp(last.pushed ? last.pushed : last.taken, from, to);
  const int64_t taken = std::clamp(last.taken, pushed, to);
  const int64_t done = std::clamp(last.done, taken, to);
  w.unqueued_ns.fetch_add(uint64_t(pushed - from), std::memory_order_relaxed);
  w.queued_ns.fetch_add(uint64_t(taken - pushed), std::memory_order_relaxed);
  w.running_ns.fetch_add(uint64_t(done - taken), std::memory_order_relaxed);
  w.wake_ns.fetch_add(uint64_t(to - done), std::memory_order_relaxed);
  if (taken > pushed) {
    int64_t most_idle = 0;
    for (uint32_t i = 0; i < workers; ++i) {
      int64_t busy = 0;
      const uint64_t n = g_workers[i].count.load(std::memory_order_acquire);
      for (uint64_t k = n; k-- > 0 && n - k < kRing / 2;) {
        const Job& job = g_workers[i].jobs[k % kRing];
        if (job.done < pushed) break;
        busy += std::max<int64_t>(0, std::min(job.done, taken) - std::max(job.taken, pushed));
      }
      most_idle = std::max(most_idle, taken - pushed - busy);
    }
    w.queued_while_idle_ns.fetch_add(uint64_t(std::max<int64_t>(0, most_idle)), std::memory_order_relaxed);
  }
  if (FunctionStat* s = StatOf(last.function)) s->waited_ns.fetch_add(uint64_t(to - from), std::memory_order_relaxed);
  LogPool();
}

void WakeForQueued(PPCContext& ctx, uint8_t* base) {
  const uint32_t awake = Get(Host(base, kPool + kAwake)) & kAllAwake;
  const uint32_t queued = Get(Host(base, kPool + kQueued)), awake_count = uint32_t(std::popcount(awake));
  if (queued <= awake_count || awake == kAllAwake) return;
  uint32_t wanted = queued - awake_count;
  const PPCContext saved = ctx;
  for (uint32_t i = 0; i < kWorkers && wanted; ++i) {
    if (awake & (1u << i)) continue;
    --wanted;
    ctx.r3.u64 = Get(Host(base, kPool + kEvents + 4 * i));
    __imp__sub_8378F988(ctx, base);
    g_added_wakes.fetch_add(1, std::memory_order_relaxed);
  }
  ctx = saved;
}

}  // namespace

namespace gtav {

MainPoolWait::MainPoolWait(PoolWait kind) : kind_(kind) {
  if (On() && OnMain()) from_ = Now();
}

MainPoolWait::~MainPoolWait() {
  if (from_) EndWait(kind_, from_);
}

}  // namespace gtav

REX_HOOK_RAW(sub_8321D180) {
  const uint32_t pool = ctx.r3.u32;
  if (On() && pool == 0) NotePush(ctx.r5.u32);
  __imp__sub_8321D180(ctx, base);
  const int32_t wake = REXCVAR_GET(gtav_pool_wake_queued);
  if (wake && pool == 0 && (wake > 1 || OnMain())) WakeForQueued(ctx, base);
}

REX_HOOK_RAW(sub_8321CF20) {
  if (!On() || ctx.r3.u32 != kPool) return __imp__sub_8321CF20(ctx, base);
  if (!t_worker) {
    const uint32_t i = g_worker_count.fetch_add(1, std::memory_order_acq_rel);
    if (i >= kWorkers) return __imp__sub_8321CF20(ctx, base);
    t_worker = &g_workers[i];
  }
  FinishJob();
  __imp__sub_8321CF20(ctx, base);
  TakeJob(base, ctx.r3.u32);
}

REX_HOOK_RAW(sub_83216200) {
  const gtav::MainPoolWait wait(PoolWait::kPacket);
  __imp__sub_83216200(ctx, base);
}

REX_HOOK_RAW(sub_8321CEE0) {
  const gtav::MainPoolWait wait(PoolWait::kTask);
  __imp__sub_8321CEE0(ctx, base);
}

REX_HOOK_RAW(sub_8321E5A8) {
  const gtav::MainPoolWait wait(PoolWait::kTasks);
  __imp__sub_8321E5A8(ctx, base);
}

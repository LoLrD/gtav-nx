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
#include <utility>
#include <vector>

REXCVAR_DEFINE_INT32(gtav_pool_wake_queued, 0, "GTAV",
                     "Wake as many idle workers of the game's job pool as jobs are queued past the awake ones: 0 = the "
                     "game's own rule, 1 = for the main thread's jobs, 2 = for every thread's");
REXCVAR_DEFINE_BOOL(gtav_diag_pool_jobs, false, "GTAV",
                    "Diagnostics: how long the main thread waits for the job pool and the task manager, what its waits for "
                    "a scene scan are made of and how long the job pool's jobs run, logged every 10 s as [pool-waits] and "
                    "[pool-jobs]")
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
constexpr uint32_t kScanStart = Data(0x835A, 0x20E0);
constexpr uint32_t kScanPart = Data(0x8359, 0xC820);
constexpr uint32_t kWorkers = 4;
constexpr uint32_t kAllAwake = (1u << kWorkers) - 1;
constexpr uint32_t kPushSlots = 4096;
constexpr uint32_t kRing = 256;
constexpr uint32_t kFunctions = 64;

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
  uint32_t function = 0, counter = 0;
  int64_t taken = 0, done = 0;
};

struct Worker {
  std::array<Job, kRing> jobs;
  std::atomic<uint64_t> count{0};
  std::atomic<uint32_t> counter{0};
  std::atomic<int64_t> taken{0};
};

struct PushSlot {
  std::atomic<uint32_t> entry{0};
  std::atomic<int64_t> at{0};
};

struct FunctionStat {
  std::atomic<uint32_t> function{0};
  std::atomic<uint64_t> jobs{0}, run_ns{0}, longest_ns{0}, delay_ns{0};
};

struct WaitStat {
  std::atomic<uint64_t> waits{0}, total_ns{0};
};

struct ScanStat {
  std::atomic<uint64_t> unstarted_ns{0}, running_ns{0}, woken_ns{0}, unseen_ns{0};
};

std::array<Worker, kWorkers> g_workers;
std::atomic<uint32_t> g_worker_count{0};
std::array<PushSlot, kPushSlots> g_pushes;
std::array<FunctionStat, kFunctions> g_functions;
std::array<WaitStat, size_t(PoolWait::kKinds)> g_waits;
ScanStat g_scan;
std::atomic<uint64_t> g_main_pushes{0}, g_other_pushes{0}, g_added_wakes{0};
std::atomic<int64_t> g_logged_at{0};

thread_local Worker* t_worker = nullptr;
thread_local Job t_job;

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

uint32_t CounterOf(uint8_t* base, uint32_t entry, uint32_t function) {
  if (function == kScanStart) return Get(Host(base, entry + 24));
  if (function == kScanPart) return Get(Host(base, entry + 16));
  return 0;
}

void TakeJob(uint8_t* base, uint32_t entry) {
  if (!entry) return;
  const uint32_t function = Get(Host(base, entry + 48));
  t_job = {function, CounterOf(base, entry, function), Now(), 0};
  const PushSlot& slot = SlotOf(entry);
  if (slot.entry.load(std::memory_order_acquire) == entry)
    if (FunctionStat* s = StatOf(function))
      s->delay_ns.fetch_add(uint64_t(t_job.taken - slot.at.load(std::memory_order_relaxed)), std::memory_order_relaxed);
  if (!t_worker || !t_job.counter) return;
  t_worker->taken.store(t_job.taken, std::memory_order_relaxed);
  t_worker->counter.store(t_job.counter, std::memory_order_release);
}

void FinishJob() {
  if (!t_job.function) return;
  t_job.done = Now();
  const uint64_t run = uint64_t(t_job.done - t_job.taken);
  if (FunctionStat* s = StatOf(t_job.function)) {
    s->jobs.fetch_add(1, std::memory_order_relaxed);
    s->run_ns.fetch_add(run, std::memory_order_relaxed);
    AddMax(s->longest_ns, run);
  }
  if (t_worker && t_job.counter) {
    const uint64_t n = t_worker->count.load(std::memory_order_relaxed);
    t_worker->jobs[n % kRing] = t_job;
    t_worker->count.store(n + 1, std::memory_order_release);
    t_worker->counter.store(0, std::memory_order_release);
  }
  t_job.function = 0;
}

void LogPool() {
  const int64_t now = Now() / 1000000000;
  int64_t last = g_logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_logged_at.compare_exchange_strong(last, now) || !last) return;
  const auto take = [](std::atomic<uint64_t>& v) { return v.exchange(0, std::memory_order_relaxed); };
  const auto ms = [&](std::atomic<uint64_t>& v) { return double(take(v)) / 1e6; };
  static constexpr const char* kNames[] = {"scene jobs", "job packets", "the task manager's single tasks",
                                           "the task manager's task groups"};
  for (size_t k = 0; k < g_waits.size(); ++k) {
    const uint64_t waits = take(g_waits[k].waits);
    const double total = ms(g_waits[k].total_ns);
    std::string parts;
    if (PoolWait(k) == PoolWait::kScene) {
      const double unstarted = ms(g_scan.unstarted_ns), running = ms(g_scan.running_ns), woken = ms(g_scan.woken_ns);
      parts = fmt::format("; by the last job of the scan waited for: not started {:.1f}, running {:.1f}, finished and the "
                          "main thread not running {:.1f}, no such job seen {:.1f} ms",
                          unstarted, running, woken, ms(g_scan.unseen_ns));
    }
    REXLOG_INFO("[pool-waits] 10 s, the main thread's waits for {}: {} waits {:.1f} ms{}", kNames[k], waits, total, parts);
  }
  std::vector<std::pair<double, std::string>> lines;
  for (FunctionStat& s : g_functions) {
    const uint32_t function = s.function.load(std::memory_order_relaxed);
    const uint64_t jobs = take(s.jobs);
    const double run = ms(s.run_ns), longest = ms(s.longest_ns), delay = ms(s.delay_ns);
    if (function && jobs)
      lines.emplace_back(run, fmt::format(" {:08X} {} jobs {:.1f} ms, longest {:.2f}, taken after {:.3f} ms;", function,
                                          jobs, run, longest, delay / double(jobs)));
  }
  std::sort(lines.rbegin(), lines.rend());
  std::string all;
  for (const auto& [run, line] : lines) all += line;
  REXLOG_INFO("[pool-jobs] 10 s, {} pushes by the main thread, {} by others, {} added wakes (gtav_pool_wake_queued {}); by "
              "the function a worker took from the queue:{}", take(g_main_pushes), take(g_other_pushes), take(g_added_wakes),
              REXCVAR_GET(gtav_pool_wake_queued), all);
}

void SplitScanWait(uint32_t counter, int64_t from, int64_t to) {
  Job last;
  const uint32_t workers = std::min(g_worker_count.load(std::memory_order_acquire), kWorkers);
  for (uint32_t i = 0; i < workers; ++i) {
    const Worker& w = g_workers[i];
    if (w.counter.load(std::memory_order_acquire) == counter) last = {0, counter, w.taken.load(std::memory_order_relaxed), to};
    const uint64_t n = w.count.load(std::memory_order_acquire);
    for (uint64_t k = n; k-- > 0 && n - k < kRing / 2;) {
      const Job& job = w.jobs[k % kRing];
      if (job.done < from) break;
      if (job.counter == counter && job.done > last.done) last = job;
    }
  }
  if (!last.counter) {
    g_scan.unseen_ns.fetch_add(uint64_t(to - from), std::memory_order_relaxed);
    return;
  }
  const int64_t taken = std::clamp(last.taken, from, to), done = std::clamp(last.done, taken, to);
  g_scan.unstarted_ns.fetch_add(uint64_t(taken - from), std::memory_order_relaxed);
  g_scan.running_ns.fetch_add(uint64_t(done - taken), std::memory_order_relaxed);
  g_scan.woken_ns.fetch_add(uint64_t(to - done), std::memory_order_relaxed);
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

MainPoolWait::MainPoolWait(PoolWait kind, uint32_t counter) : kind_(kind), counter_(counter) {
  if (On() && OnMain()) from_ = Now();
}

MainPoolWait::~MainPoolWait() {
  if (!from_) return;
  const int64_t to = Now();
  WaitStat& w = g_waits[size_t(kind_)];
  w.waits.fetch_add(1, std::memory_order_relaxed);
  w.total_ns.fetch_add(uint64_t(to - from_), std::memory_order_relaxed);
  if (counter_) SplitScanWait(counter_, from_, to);
  LogPool();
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
    if (i < kWorkers) t_worker = &g_workers[i];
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

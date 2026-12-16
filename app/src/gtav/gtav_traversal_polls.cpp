#include "gtav_thread_roles.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

#if REX_PLATFORM_SWITCH
#include <threading_switch.h>
#else
#include <dlfcn.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_diag_traversal_polls, false, "GTAV",
                    "Diagnostics: the guest's polling waits for scene jobs (sub_83585010, the object's pending count) and "
                    "for scene traversal (sub_83587B50), every sysIpcYield (sub_832163E8) and sysIpcSleep "
                    "(sub_832163F0) timed by caller and by thread (the main thread or another), the main thread's other "
                    "polls by return address, and the census of the jobs (sub_835A20E0): who ran them, on which core, "
                    "how long after their push and who brought the pending count to 0; logged every 10 s as [polls] "
                    "and [jobs]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_BOOL(gtav_main_runs_own_scene_jobs, false, "GTAV",
                    "While the main thread waits for an object's scene jobs, it takes the ones still queued for that "
                    "object (the job and the parts it splits into) and runs them itself instead of yielding; another "
                    "job it finds first goes back to the queue. Read on the fly; logged every 10 s as [main-helps]");
#if REX_PLATFORM_SWITCH
extern "C" char _start;
#endif

REX_EXTERN(__imp__sub_83585010);
REX_EXTERN(sub_8321CF20);
REX_EXTERN(sub_8321D180);
REX_EXTERN(sub_8359C820);
REX_EXTERN(sub_835A20E0);
REX_EXTERN(__imp__sub_83587B50);
REX_EXTERN(__imp__sub_832163E8);
REX_EXTERN(__imp__sub_832163F0);
REX_EXTERN(__imp__sub_835A3058);
REX_EXTERN(__imp__sub_835A20E0);
REX_EXTERN(__imp__sub_835A0950);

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

constexpr int kCallers = 64;

struct Caller {
  uintptr_t at = 0;
  uint64_t calls = 0, ns = 0;
};

std::array<Caller, kCallers> g_callers{};

constexpr int kWorkers = 16;
constexpr int kPushes = 64;

struct Worker {
  std::atomic<const rex::system::XThread*> thread{nullptr};
  std::atomic<uint64_t> jobs{0}, run_ns{0}, delay_ns{0}, delayed{0}, delay_max_ns{0}, last{0}, traversal{0},
      published{0};
  std::array<std::atomic<uint64_t>, 4> cores{};
};

struct Push {
  std::atomic<uint32_t> counter{0};
  std::atomic<int64_t> at{0};
};

std::array<Worker, kWorkers> g_workers{};
std::array<Push, kPushes> g_pushes{};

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

int64_t NowNs() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

#if REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && REX_ARCH_ARM64)
constexpr uint32_t kPhysOffset = 0x1000;
#else
constexpr uint32_t kPhysOffset = 0;
#endif

uint32_t GuestWord(uint8_t* base, uint32_t va) {
  uint32_t v;
  __builtin_memcpy(&v, base + va + (va >= 0xE0000000u ? kPhysOffset : 0u), 4);
  return __builtin_bswap32(v);
}

int Core() {
#if REX_PLATFORM_SWITCH
  return RexSwitchCurrentCore();
#else
  return -1;
#endif
}

void Add(Bucket& bucket, Clock::time_point from) {
  bucket.calls.fetch_add(1, std::memory_order_relaxed);
  bucket.ns.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - from).count()),
                      std::memory_order_relaxed);
}

void NoteCaller(uintptr_t at, Clock::time_point from) {
  const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - from).count());
  const size_t start = size_t((at >> 2) * 0x9E3779B97F4A7C15ull >> 58);
  for (size_t k = 0; k < kCallers; ++k) {
    Caller& c = g_callers[(start + k) % kCallers];
    if (c.at == at || c.at == 0) {
      c.at = at;
      ++c.calls;
      c.ns += ns;
      return;
    }
  }
}

std::string CallerName(uintptr_t at) {
#if REX_PLATFORM_SWITCH
  return fmt::format("image+0x{:x}", at - reinterpret_cast<uintptr_t>(&_start));
#else
  Dl_info info{};
  if (dladdr(reinterpret_cast<const void*>(at), &info) && info.dli_sname)
    return fmt::format("{}+0x{:x}", info.dli_sname, at - reinterpret_cast<uintptr_t>(info.dli_saddr));
  return fmt::format("0x{:x}", at);
#endif
}

Worker* WorkerOf(const rex::system::XThread* thread) {
  for (Worker& w : g_workers) {
    const rex::system::XThread* seen = w.thread.load(std::memory_order_acquire);
    if (seen == thread)
      return &w;
    if (!seen) {
      const rex::system::XThread* expected = nullptr;
      if (w.thread.compare_exchange_strong(expected, thread, std::memory_order_acq_rel) || expected == thread)
        return &w;
    }
  }
  return nullptr;
}

struct Taken {
  uint64_t calls;
  double ms;
};

Taken Take(Bucket& bucket) {
  return {bucket.calls.exchange(0, std::memory_order_relaxed),
          double(bucket.ns.exchange(0, std::memory_order_relaxed)) / 1e6};
}

void LogCallers() {
  std::array<Caller, kCallers> all = g_callers;
  g_callers.fill(Caller{});
  std::sort(all.begin(), all.end(), [](const Caller& a, const Caller& b) { return a.ns > b.ns; });
  std::string line;
  for (int k = 0; k < 8 && all[k].at; ++k)
    line += fmt::format("{}{} {} calls {:.1f} ms", k ? "; " : "", CallerName(all[k].at), all[k].calls,
                        double(all[k].ns) / 1e6);
  REXLOG_INFO("[polls] 10 s, the main thread's other sysIpcYield and sysIpcSleep(0) by return address: {}",
              line.empty() ? std::string("none") : line);
}

void LogJobs() {
  std::string line;
  for (Worker& w : g_workers) {
    const rex::system::XThread* thread = w.thread.load(std::memory_order_acquire);
    if (!thread)
      break;
    const uint64_t jobs = w.jobs.exchange(0, std::memory_order_relaxed);
    const uint64_t run = w.run_ns.exchange(0, std::memory_order_relaxed);
    const uint64_t delay = w.delay_ns.exchange(0, std::memory_order_relaxed);
    const uint64_t delayed = w.delayed.exchange(0, std::memory_order_relaxed);
    const uint64_t delay_max = w.delay_max_ns.exchange(0, std::memory_order_relaxed);
    const uint64_t last = w.last.exchange(0, std::memory_order_relaxed);
    const uint64_t traversal = w.traversal.exchange(0, std::memory_order_relaxed);
    const uint64_t published = w.published.exchange(0, std::memory_order_relaxed);
    std::string cores;
    for (size_t c = 0; c < w.cores.size(); ++c)
      cores += fmt::format("{}{}", c ? "/" : "", w.cores[c].exchange(0, std::memory_order_relaxed));
    if (!jobs && !traversal && !published)
      continue;
    line += fmt::format("{}{}{}: {} jobs {:.1f} ms, {} last of their count, start {:.3f} ms after the push on "
                        "average ({:.3f} at most), cores {}, {} traversal jobs, {} traversal results published",
                        line.empty() ? "" : "; ", thread->thread_name(), thread->main_thread() ? " (main)" : "", jobs,
                        double(run) / 1e6, last, delayed ? double(delay) / double(delayed) / 1e6 : 0.0,
                        double(delay_max) / 1e6, cores, traversal, published);
  }
  REXLOG_INFO("[jobs] 10 s, scene jobs (sub_835A20E0), traversal jobs (sub_835A0950) and published traversal "
              "results (sub_83587E50) by thread: {}",
              line.empty() ? std::string("none") : line);
}

void LogPolls() {
  if (Who() != 0)
    return;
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
  LogCallers();
  LogJobs();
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

void NotePush(uint32_t counter) {
  const size_t start = size_t(counter >> 3) % kPushes;
  for (size_t k = 0; k < kPushes; ++k) {
    Push& p = g_pushes[(start + k) % kPushes];
    uint32_t seen = p.counter.load(std::memory_order_acquire);
    if (seen == 0 && !p.counter.compare_exchange_strong(seen, counter))
      seen = p.counter.load(std::memory_order_acquire);
    if (seen == 0 || seen == counter) {
      p.at.store(NowNs(), std::memory_order_release);
      return;
    }
  }
}

int64_t PushedAt(uint32_t counter) {
  const size_t start = size_t(counter >> 3) % kPushes;
  for (size_t k = 0; k < kPushes; ++k) {
    const Push& p = g_pushes[(start + k) % kPushes];
    const uint32_t seen = p.counter.load(std::memory_order_acquire);
    if (seen == counter)
      return p.at.load(std::memory_order_acquire);
    if (!seen)
      return 0;
  }
  return 0;
}

void RunJob(PPCContext& ctx, uint8_t* base) {
  const uint32_t job = ctx.r3.u32;
  const uint32_t counter = GuestWord(base, job + 24);
  const int64_t start = NowNs();
  const int64_t pushed = PushedAt(counter);
  const int core = Core();
  __imp__sub_835A20E0(ctx, base);
  const int64_t end = NowNs();
  Worker* w = WorkerOf(rex::system::XThread::GetCurrentThread());
  if (!w)
    return;
  w->jobs.fetch_add(1, std::memory_order_relaxed);
  w->run_ns.fetch_add(uint64_t(end - start), std::memory_order_relaxed);
  if (pushed && start >= pushed) {
    const uint64_t delay = uint64_t(start - pushed);
    w->delay_ns.fetch_add(delay, std::memory_order_relaxed);
    w->delayed.fetch_add(1, std::memory_order_relaxed);
    uint64_t most = w->delay_max_ns.load(std::memory_order_relaxed);
    while (delay > most && !w->delay_max_ns.compare_exchange_weak(most, delay, std::memory_order_relaxed)) {
    }
  }
  if (counter && GuestWord(base, counter) == 0)
    w->last.fetch_add(1, std::memory_order_relaxed);
  if (core >= 0 && core < 4)
    w->cores[size_t(core)].fetch_add(1, std::memory_order_relaxed);
}

void CountOnThread(std::atomic<uint64_t> Worker::*counter) {
  if (Worker* w = WorkerOf(rex::system::XThread::GetCurrentThread()))
    (w->*counter).fetch_add(1, std::memory_order_relaxed);
}

constexpr uint32_t kScenePool = 0x83D27D60;
constexpr uint32_t kSceneJob = 0x835A20E0;
constexpr uint32_t kScenePart = 0x8359C820;
constexpr uint32_t kScratchFlag = 0x10000;
constexpr uint32_t kScratchBytes = 24576;

struct Helps {
  std::atomic<uint64_t> waits{0}, jobs{0}, parts{0}, ns{0}, put_back{0};
  int64_t logged_at = 0;
} g_helps;

uint32_t g_scratch = 0;

uint8_t GuestByte(uint8_t* base, uint32_t va) { return base[va + (va >= 0xE0000000u ? kPhysOffset : 0u)]; }

void SetGuestWord(uint8_t* base, uint32_t va, uint32_t value) {
  const uint32_t swapped = __builtin_bswap32(value);
  __builtin_memcpy(base + va + (va >= 0xE0000000u ? kPhysOffset : 0u), &swapped, 4);
}

bool WaitedFor(uint8_t* base, uint32_t entry, uint32_t counter) {
  if (GuestWord(base, entry + 40) || GuestWord(base, entry + 44)) return false;
  const uint32_t fn = GuestWord(base, entry + 48);
  if (fn == kSceneJob)
    return GuestWord(base, entry + 24) == counter && !(GuestWord(base, entry + 56) & kScratchFlag);
  if (fn == kScenePart) return GuestWord(base, entry + 16) == counter && GuestWord(base, entry + 60) <= kScratchBytes;
  return false;
}

bool RunWaitedJob(PPCContext& ctx, uint8_t* base, uint32_t counter) {
  ctx.r3.u64 = kScenePool;
  sub_8321CF20(ctx, base);
  const uint32_t entry = ctx.r3.u32;
  if (!entry) return false;
  if (!WaitedFor(base, entry, counter)) {
    ctx.r3.u64 = GuestByte(base, entry + 95) >> 7;
    ctx.r4.u64 = GuestByte(base, entry + 94);
    ctx.r5.u64 = entry;
    sub_8321D180(ctx, base);
    g_helps.put_back.fetch_add(1, std::memory_order_relaxed);
    return false;
  }
  const bool part = GuestWord(base, entry + 48) == kScenePart;
  if (GuestWord(base, entry + 56) & kScratchFlag) {
    if (!g_scratch) g_scratch = rex::system::kernel_memory()->SystemHeapAlloc(kScratchBytes, 128);
    SetGuestWord(base, entry, g_scratch);
  }
  ctx.r3.u64 = entry;
  if (part)
    sub_8359C820(ctx, base);
  else
    sub_835A20E0(ctx, base);
  (part ? g_helps.parts : g_helps.jobs).fetch_add(1, std::memory_order_relaxed);
  return true;
}

void LogHelps() {
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count();
  if (!g_helps.logged_at) g_helps.logged_at = now;
  if (now - g_helps.logged_at < 10) return;
  g_helps.logged_at = now;
  REXLOG_INFO("[main-helps] 10 s: {} scene job waits, the main thread ran {} of the waited jobs and {} of their parts "
              "itself ({:.1f} ms), {} other jobs put back (gtav_main_runs_own_scene_jobs)",
              g_helps.waits.exchange(0, std::memory_order_relaxed), g_helps.jobs.exchange(0, std::memory_order_relaxed),
              g_helps.parts.exchange(0, std::memory_order_relaxed),
              double(g_helps.ns.exchange(0, std::memory_order_relaxed)) / 1e6,
              g_helps.put_back.exchange(0, std::memory_order_relaxed));
}

void RunWaitedJobs(PPCContext& ctx, uint8_t* base) {
  const PPCContext saved = ctx;
  const uint32_t counter = ctx.r3.u32 + 172;
  const int64_t from = NowNs();
  g_helps.waits.fetch_add(1, std::memory_order_relaxed);
  while (GuestWord(base, counter) && RunWaitedJob(ctx, base, counter)) {
  }
  g_helps.ns.fetch_add(uint64_t(NowNs() - from), std::memory_order_relaxed);
  ctx = saved;
  LogHelps();
}

void WaitForSceneJobs(PPCContext& ctx, uint8_t* base) {
  if (REXCVAR_GET(gtav_main_runs_own_scene_jobs) && Who() == 0) RunWaitedJobs(ctx, base);
  __imp__sub_83585010(ctx, base);
}

}  // namespace

namespace gtav {

void NotePublisher() {
  NoteWaitedThread();
  if (On())
    CountOnThread(&Worker::published);
}

}  // namespace gtav

REX_HOOK_RAW(sub_83585010) {
  if (!On())
    return WaitForSceneJobs(ctx, base);
  TimedWait(kJobs, ctx, base, WaitForSceneJobs);
}

REX_HOOK_RAW(sub_83587B50) {
  if (!On())
    return __imp__sub_83587B50(ctx, base);
  TimedWait(kTraversal, ctx, base, __imp__sub_83587B50);
}

REX_HOOK_RAW(sub_832163E8) {
  if (!On())
    return __imp__sub_832163E8(ctx, base);
  const uintptr_t at = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
  const Clock::time_point from = Clock::now();
  __imp__sub_832163E8(ctx, base);
  Add(g_polls.yields[Who()][t_site], from);
  if (Who() == 0 && t_site == kElsewhere)
    NoteCaller(at, from);
}

REX_HOOK_RAW(sub_832163F0) {
  if (!On())
    return __imp__sub_832163F0(ctx, base);
  const uintptr_t at = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
  const int longer = ctx.r3.u32 ? 1 : 0;
  const Clock::time_point from = Clock::now();
  __imp__sub_832163F0(ctx, base);
  Add(g_polls.sleeps[Who()][longer], from);
  if (Who() == 0 && !longer && t_site == kElsewhere)
    NoteCaller(at, from);
  LogPolls();
}

REX_HOOK_RAW(sub_835A3058) {
  if (On())
    NotePush(ctx.r3.u32 + 172);
  __imp__sub_835A3058(ctx, base);
}

REX_HOOK_RAW(sub_835A20E0) {
  gtav::NoteWaitedThread();
  if (On())
    RunJob(ctx, base);
  else
    __imp__sub_835A20E0(ctx, base);
}

REX_HOOK_RAW(sub_835A0950) {
  gtav::NoteWaitedThread();
  __imp__sub_835A0950(ctx, base);
  if (On())
    CountOnThread(&Worker::traversal);
}

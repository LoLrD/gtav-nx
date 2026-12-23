#include "gtav_guest.h"
#include "gtav_race.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/ppc/func.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>

REXCVAR_DEFINE_BOOL(gtav_diag_particles, false, "GTAV",
                    "Diagnostics: what the part of the particle update the main thread waits for is made of, by the size of the "
                    "pool tasks' batch, for every update and for those the main thread waited a ms or more for; logged every 10 s as "
                    "[particles]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REXCVAR_DEFINE_INT32(gtav_particles_batch, 10, "GTAV",
                     "Particle events a pool task takes at a time; the last batch holds the particle update and the main thread. "
                     "10 = the game's own code, 0 = 10 and 1 in turns of 1.6 s to compare them in one run")
    .range(0, 10);

REX_EXTERN(__imp__sub_82EF85C0);
REX_EXTERN(__imp__sub_8357BB08);
REX_EXTERN(__imp__sub_831A1020);
REX_EXTERN(__imp__sub_8317EE08);
REX_EXTERN(__imp__sub_831A18C8);
REX_EXTERN(__imp__sub_8319E308);
REX_EXTERN(__imp__sub_8317AB30);
REX_EXTERN(__imp__sub_8317AB70);
REX_EXTERN(sub_8317B8B0);
REX_EXTERN(sub_8317EED0);
REX_EXTERN(sub_8318AD78);
REX_EXTERN(sub_8319E008);
REX_EXTERN(sub_8319E298);

namespace {
using namespace gtav::guest;

constexpr uint32_t kManager = (0x83B2u << 16) + 30184;
constexpr int64_t kWaited = 1'000'000;

enum Part : size_t { kStarted, kLists, kItems, kLeft, kFinish, kListsCpu, kItemsCpu, kCame, kWait, kTasks, kTaskDelay, kTaskRun, kParts };
using Parts = std::array<int64_t, kParts>;

struct Update {
  std::atomic<int64_t> start{0}, begin{0}, lists{0}, items{0}, left{0};
  std::atomic<int64_t> begin_cpu{0}, lists_cpu{0}, items_cpu{0}, posted{0};
  std::atomic<int64_t> tasks{0}, task_delay{0}, task_run{0};
  std::atomic<int> phase{0}, batch{10};
} g_update;

struct Group {
  int64_t updates = 0, waited = 0;
  Parts sum{}, waited_sum{}, longest{};
  std::array<std::atomic<uint64_t>, 7> counts{};
};

std::array<Group, 2> g_groups;
int64_t g_logged = 0;

bool On() {
  static const bool on = REXCVAR_GET(gtav_diag_particles);
  return on;
}

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int64_t Cpu() { return int64_t(gtav::Race::Now(gtav::Race::kThread)); }

std::string Text(const Parts& p, int64_t n) {
  const auto ms = [&](Part part) { return double(p[part]) / 1e6 / double(n); };
  const double tasks = double(p[kTasks]) / double(n), each = p[kTasks] ? 1e6 * double(p[kTasks]) : 1.0;
  return fmt::format("began {:.2f} ms after the start, effects {:.2f} ({:.2f} on the core), events {:.2f} ({:.2f}), left for the thread "
                     "{:.2f}, until the main thread went on {:.2f}; the main thread came {:.2f} after the start and waited {:.2f}; {:.1f} pool tasks, each "
                     "taken after {:.2f}, ran {:.2f}",
                     ms(kStarted), ms(kLists), ms(kListsCpu), ms(kItems), ms(kItemsCpu), ms(kLeft), ms(kFinish), ms(kCame), ms(kWait),
                     tasks, double(p[kTaskDelay]) / each, double(p[kTaskRun]) / each);
}

void Log(int64_t now) {
  if (now - g_logged < 10'000'000'000) return;
  const bool first = g_logged == 0;
  g_logged = now;
  for (const bool own : {true, false}) {
    Group& g = g_groups[own];
    std::array<double, 7> c;
    for (size_t i = 0; i < c.size(); ++i) c[i] = double(g.counts[i].exchange(0, std::memory_order_relaxed));
    if (!first && g.updates) {
      const double n = c[0] > 0 ? c[0] : 1.0;
      REXLOG_INFO("[particles] 10 s, {}, {} updates: {}; effects {:.0f} ({:.0f} waited for), events {:.0f} ({:.0f}), points {:.0f} "
                  "({:.0f}); {} the main thread waited 1 ms or more for: {}; the longest wait: {}",
                  own ? "batches of 10" : "smaller batches", g.updates, Text(g.sum, g.updates), c[1] / n, c[2] / n, c[3] / n, c[4] / n,
                  c[5] / n, c[6] / n, g.waited, g.waited ? Text(g.waited_sum, g.waited) : std::string("none"), Text(g.longest, 1));
    }
    g.updates = g.waited = 0;
    g.sum = g.waited_sum = g.longest = {};
  }
}

void ListsDone() {
  Update& u = g_update;
  if (u.phase.load() != 1 || u.lists.load()) return;
  u.lists_cpu = Cpu();
  u.lists = Now();
}

void Count(uint8_t* base) {
  const uint32_t manager = Get(Host(base, kManager));
  const uint32_t effects = Get(Host(base, manager + 688)) >> 16, waited_effects = Get(Host(base, manager + 696));
  const uint32_t events = Get(Host(base, manager + 676)) >> 16, waited_events = Get(Host(base, manager + 692));
  const uint32_t list = Get(Host(base, manager + 672));
  uint64_t points = 0, waited_points = 0;
  for (uint32_t i = 0; i < events; ++i) {
    const uint32_t entry = list + 16 * i, effect = Get(Host(base, entry)), index = Get(Host(base, entry + 4));
    const uint32_t event = Get(Host(base, effect + 24)) + 352 * index;
    const uint32_t n = Get(Host(base, event + 28));
    points += n;
    if (i < waited_events) waited_points += n;
  }
  const std::array<uint64_t, 7> add{1, effects, waited_effects, events, waited_events, points, waited_points};
  Group& g = g_groups[g_update.batch.load() == 10];
  for (size_t i = 0; i < add.size(); ++i) g.counts[i].fetch_add(add[i], std::memory_order_relaxed);
}

void MainWaited(int64_t came, int64_t resumed) {
  Update& u = g_update;
  if (u.phase.load() != 1) return;
  const int64_t begin = u.begin, lists = u.lists, items = u.items, left = u.left;
  Parts p{};
  p[kStarted] = begin - u.start;
  if (lists) {
    p[kLists] = lists - begin;
    p[kListsCpu] = u.lists_cpu - u.begin_cpu;
    p[kItems] = items - lists;
    p[kItemsCpu] = u.items_cpu - u.lists_cpu;
    p[kLeft] = left - items;
    p[kFinish] = resumed - left;
  }
  p[kCame] = came - u.start;
  p[kWait] = resumed - came;
  p[kTasks] = u.tasks;
  p[kTaskDelay] = u.task_delay;
  p[kTaskRun] = u.task_run;
  const bool waited = p[kWait] >= kWaited;
  Group& g = g_groups[u.batch.load() == 10];
  ++g.updates;
  g.waited += waited;
  for (size_t i = 0; i < kParts; ++i) {
    g.sum[i] += p[i];
    if (waited) g.waited_sum[i] += p[i];
  }
  if (p[kWait] > g.longest[kWait]) g.longest = p;
  Log(resumed);
}

constexpr uint32_t kArena = 0x14000;
constexpr uint32_t kFrame = 432;
constexpr uint32_t kTaskId = (0x83CFu << 16) + 12783;

struct TaskFrame {
  PPCContext& ctx;
  uint8_t* base;
  uint32_t at;

  uint32_t Read(uint32_t offset) const { return Get(Host(base, at + offset)); }
  void Write(uint32_t offset, uint32_t v) const { Put(Host(base, at + offset), v); }

  uint32_t Reserve(uint32_t size) const {
    const uint32_t cursor = Read(84), end = cursor + size;
    if (end > Read(148) + kArena) return 0;
    Write(84, end);
    return cursor;
  }

  void Rewind(uint32_t cursor) const {
    Write(84, cursor);
    Write(88, cursor >= Read(148) + kArena);
  }

  template <typename... Args>
  uint32_t Call(PPCFunc* function, Args... args) const {
    PPCRegister* const regs[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7};
    size_t i = 0;
    ((regs[i++]->u64 = uint32_t(args)), ...);
    function(ctx, base);
    return ctx.r3.u32;
  }

  uint32_t Copy(uint32_t from, uint32_t size, uint32_t to) const { return Call(sub_8317B8B0, at + 80, from, size, to, 16); }
  void Fail(uint32_t why) const { Call(sub_8317EED0, at + 112, at + 224, why); }
};

void PutMarked(uint8_t* base, uint32_t at, uint32_t v) {
  Put(Host(base, at), v);
  Mark(base, at, 4);
}

uint32_t TakeEvents(uint8_t* base, uint32_t counter, uint32_t n) {
  uint32_t* const word = reinterpret_cast<uint32_t*>(Host(base, counter));
  uint32_t seen = __atomic_load_n(word, __ATOMIC_RELAXED);
  while (!__atomic_compare_exchange_n(word, &seen, __builtin_bswap32(__builtin_bswap32(seen) + n), true, __ATOMIC_ACQ_REL,
                                      __ATOMIC_RELAXED)) {
  }
  Mark(base, counter, 4);
  return __builtin_bswap32(seen);
}

void RunTask(PPCContext& ctx, uint8_t* base, uint32_t batch) {
  const uint64_t r1 = ctx.r1.u64;
  const uint32_t block = ctx.r3.u32, shared = Get(Host(base, block + 4)), stats = Get(Host(base, block + 12));
  const TaskFrame f{ctx, base, ctx.r1.u32 - kFrame};
  const uint32_t stack = f.at - kArena - 16, arena = (stack + 80 + 15) & ~15u;
  Put(Host(base, f.at), ctx.r1.u32);
  Put(Host(base, stack), ctx.r1.u32);
  ctx.r1.u64 = stack;
  f.Write(144, kArena);
  f.Write(148, arena);
  f.Write(80, f.at + 144);
  f.Write(84, arena);
  f.Write(88, 0);
  f.Write(92, 2);
  std::memset(Host(base, stats), 0, 32);
  Mark(base, stats, 32);
  Host(base, kTaskId)[0] = uint8_t(Get(Host(base, shared + 4)));
  Mark(base, kTaskId, 1);
  const double seconds = double(std::bit_cast<float>(Get(Host(base, shared + 8))));
  f.Write(112, f.at + 80);
  f.Write(116, shared);
  f.Write(120, stats);
  f.Write(128, f.at + 96);
  const uint32_t record = f.Reserve(176);
  if (record) Put(Host(base, record + 160), 0);
  f.Write(136, record);
  const uint32_t entries_copy = f.Reserve(160), effect_copy = f.Reserve(736), event_copy = f.Reserve(352);
  f.Write(104, entries_copy);
  f.Write(100, effect_copy);
  f.Write(108, event_copy);
  const uint32_t free = f.Read(84);
  std::memset(Host(base, f.at + 160), 0, 32);
  uint32_t ready = 0, ready_rule = 0, ready_index = ~0u, done = 0;
  const uint32_t counter = Get(Host(base, shared + 12)), list = Get(Host(base, shared + 20));
  for (;;) {
    const uint32_t first = TakeEvents(base, counter, batch), end = Get(Host(base, shared + 16));
    if (first >= end) break;
    const uint32_t n = std::min(batch, end - first), at = list + 16 * first;
    const uint32_t entries = f.Copy(at, 16 * n, entries_copy);
    for (uint32_t i = 0; i < n; ++i) {
      const uint32_t entry = entries + 16 * i, flags = Get(Host(base, entry + 12));
      if ((flags & 7) != 5) continue;
      const uint32_t effect = Get(Host(base, entry)), index = Get(Host(base, entry + 4));
      f.Write(224, effect);
      f.Write(248, index);
      std::memset(Host(base, f.at + 256), 0, 16);
      const uint32_t copy = f.Copy(effect, 736, effect_copy);
      if (!copy) {
        f.Fail(100);
        continue;
      }
      const uint32_t instance = copy + 16;
      f.Write(228, instance);
      Put(Host(base, instance + 456), copy);
      const uint32_t event = Get(Host(base, instance + 8)) + 352 * index;
      f.Write(240, event);
      f.Write(232, event);
      const uint32_t local = f.Copy(event, 352, event_copy);
      f.Write(244, local);
      std::memcpy(Host(base, f.at + 256), Host(base, instance + 192), 16);
      f.Write(236, local);
      if (!local) {
        f.Fail(101);
        continue;
      }
      if (Get(Host(base, local + 64)) == 3 || !Get(Host(base, local + 84))) continue;
      const uint32_t rule = Get(Host(base, instance));
      if (rule != ready_rule || index != ready_index) {
        std::memset(Host(base, f.at + 192), 0, 32);
        f.Rewind(free);
        if (!(f.Call(sub_8319E008, f.at + 112, f.at + 224, f.at + 192) & 0xFF)) {
          ready_rule = 0;
          ready_index = ~0u;
          continue;
        }
        ready = f.Read(84);
        ready_rule = rule;
        ready_index = index;
        PutMarked(base, block + 60, 0);
        std::memcpy(Host(base, f.at + 160), Host(base, f.at + 192), 32);
      }
      f.Rewind(ready);
      f.Call(sub_8318AD78, f.at + 112, f.at + 224, f.at + 160);
      if (f.Read(88)) {
        f.Fail(102);
        continue;
      }
      ctx.f1.f64 = seconds;
      const bool updated = f.Call(sub_8319E298, f.at + 112, f.at + 224, f.at + 160) & 0xFF;
      Put(Host(base, entry + 12), (Get(Host(base, entry + 12)) & ~8u) | (updated ? 8u : 0u));
      PutMarked(base, stats, std::max(Get(Host(base, stats)), f.Read(84) - arena));
      PutMarked(base, stats + 4, Get(Host(base, stats + 4)) + 1);
      if (done++ > 20000) break;
    }
    if (at) {
      std::memcpy(Host(base, at), Host(base, entries), 16 * n);
      Mark(base, at, 16 * n);
    }
  }
  ctx.r1.u64 = r1;
}

void Task(PPCContext& ctx, uint8_t* base) {
  const int batch = g_update.batch.load(std::memory_order_relaxed);
  if (batch == 10) return __imp__sub_8319E308(ctx, base);
  RunTask(ctx, base, uint32_t(batch));
}

}  // namespace

REX_HOOK_RAW(sub_82EF85C0) {
  if (On()) {
    g_update.phase = 0;
    g_update.start = Now();
  }
  __imp__sub_82EF85C0(ctx, base);
  if (On()) g_update.start = Now();
}

REX_HOOK_RAW(sub_8357BB08) {
  const int32_t batch = REXCVAR_GET(gtav_particles_batch);
  g_update.batch = batch ? batch : gtav::Race::Turn(2) == gtav::Race::kNew ? 1 : 10;
  if (On()) {
    Update& u = g_update;
    for (auto* v : {&u.lists, &u.items, &u.left, &u.tasks, &u.task_delay, &u.task_run}) *v = 0;
    u.begin_cpu = Cpu();
    u.begin = Now();
    u.phase = 1;
  }
  __imp__sub_8357BB08(ctx, base);
}

REX_HOOK_RAW(sub_831A1020) {
  if (On()) {
    ListsDone();
    g_update.posted = Now();
  }
  __imp__sub_831A1020(ctx, base);
}

REX_HOOK_RAW(sub_8317EE08) {
  if (!On()) return __imp__sub_8317EE08(ctx, base);
  ListsDone();
  __imp__sub_8317EE08(ctx, base);
  if (g_update.phase.load() != 1) return;
  g_update.items_cpu = Cpu();
  g_update.items = Now();
}

REX_HOOK_RAW(sub_831A18C8) {
  __imp__sub_831A18C8(ctx, base);
  if (!On()) return;
  if (g_update.phase.load() == 1)
    g_update.left = Now();
  else
    Count(base);
}

REX_HOOK_RAW(sub_8319E308) {
  if (!On() || g_update.phase.load() != 1) return Task(ctx, base);
  const int64_t from = Now();
  g_update.tasks.fetch_add(1);
  g_update.task_delay.fetch_add(from - g_update.posted.load());
  Task(ctx, base);
  g_update.task_run.fetch_add(Now() - from);
}

REX_HOOK_RAW(sub_8317AB30) {
  if (!On()) return __imp__sub_8317AB30(ctx, base);
  const int64_t came = Now();
  __imp__sub_8317AB30(ctx, base);
  MainWaited(came, Now());
}

REX_HOOK_RAW(sub_8317AB70) {
  if (On()) g_update.phase = 2;
  __imp__sub_8317AB70(ctx, base);
}

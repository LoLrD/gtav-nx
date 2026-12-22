#include "gtav_guest.h"
#include "gtav_race.h"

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

REXCVAR_DEFINE_BOOL(gtav_diag_particles, false, "GTAV",
                    "Diagnostics: what the part of the particle update the main thread waits for is made of, the updates it "
                    "waited for a ms or more apart from the others, logged every 10 s as [particles]")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_82EF85C0);
REX_EXTERN(__imp__sub_8357BB08);
REX_EXTERN(__imp__sub_831A1020);
REX_EXTERN(__imp__sub_8317EE08);
REX_EXTERN(__imp__sub_831A18C8);
REX_EXTERN(__imp__sub_8319E308);
REX_EXTERN(__imp__sub_8317AB30);
REX_EXTERN(__imp__sub_8317AB70);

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
  std::atomic<int> phase{0};
  std::atomic<bool> waited{false};
} g_update;

struct Group {
  int64_t updates = 0;
  Parts sum{}, longest{};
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
                     "{:.2f}, finishing {:.2f}; the main thread came {:.2f} after the start and waited {:.2f}; {:.1f} pool tasks, each "
                     "taken after {:.2f}, ran {:.2f}",
                     ms(kStarted), ms(kLists), ms(kListsCpu), ms(kItems), ms(kItemsCpu), ms(kLeft), ms(kFinish), ms(kCame), ms(kWait),
                     tasks, double(p[kTaskDelay]) / each, double(p[kTaskRun]) / each);
}

void Log(int64_t now) {
  if (now - g_logged < 10'000'000'000) return;
  const bool first = g_logged == 0;
  g_logged = now;
  for (const bool waited : {true, false}) {
    Group& g = g_groups[waited];
    std::array<double, 7> c;
    for (size_t i = 0; i < c.size(); ++i) c[i] = double(g.counts[i].exchange(0, std::memory_order_relaxed));
    if (!first && g.updates) {
      const double n = c[0] > 0 ? c[0] : 1.0;
      REXLOG_INFO("[particles] 10 s, {} updates {}: {}; effects {:.0f} ({:.0f} waited for), events {:.0f} ({:.0f}), points {:.0f} "
                  "({:.0f}); the longest wait: {}",
                  g.updates, waited ? "the main thread waited 1 ms or more for" : "it did not wait for", Text(g.sum, g.updates), c[1] / n,
                  c[2] / n, c[3] / n, c[4] / n, c[5] / n, c[6] / n, Text(g.longest, 1));
    }
    g.updates = 0;
    g.sum = g.longest = {};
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
  Group& g = g_groups[g_update.waited.load()];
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
    p[kFinish] = resumed - came >= kWaited ? resumed - left : 0;
  }
  p[kCame] = came - u.start;
  p[kWait] = resumed - came;
  p[kTasks] = u.tasks;
  p[kTaskDelay] = u.task_delay;
  p[kTaskRun] = u.task_run;
  const bool waited = p[kWait] >= kWaited;
  u.waited = waited;
  Group& g = g_groups[waited];
  ++g.updates;
  for (size_t i = 0; i < kParts; ++i) g.sum[i] += p[i];
  if (p[kWait] > g.longest[kWait]) g.longest = p;
  Log(resumed);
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
  if (!On() || g_update.phase.load() != 1) return __imp__sub_8319E308(ctx, base);
  const int64_t from = Now();
  g_update.tasks.fetch_add(1);
  g_update.task_delay.fetch_add(from - g_update.posted.load());
  __imp__sub_8319E308(ctx, base);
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
